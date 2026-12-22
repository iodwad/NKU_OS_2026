#include <vmm.h>
#include <sync.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include <error.h>
#include <pmm.h>
#include <riscv.h>
#include <kmalloc.h>

/*
  vmm design include two parts: mm_struct (mm) & vma_struct (vma)
  mm is the memory manager for the set of continuous virtual memory
  area which have the same PDT. vma is a continuous virtual memory area.
  There a linear link list for vma & a redblack link list for vma in mm.
---------------
  mm related functions:
   golbal functions
     struct mm_struct * mm_create(void)
     void mm_destroy(struct mm_struct *mm)
     int do_pgfault(struct mm_struct *mm, uint32_t error_code, uintptr_t addr)
--------------
  vma related functions:
   global functions
     struct vma_struct * vma_create (uintptr_t vm_start, uintptr_t vm_end,...)
     void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma)
     struct vma_struct * find_vma(struct mm_struct *mm, uintptr_t addr)
   local functions
     inline void check_vma_overlap(struct vma_struct *prev, struct vma_struct *next)
---------------
   check correctness functions
     void check_vmm(void);
     void check_vma_struct(void);
     void check_pgfault(void);
*/

static void check_vmm(void);
static void check_vma_struct(void);

// mm_create -  alloc a mm_struct & initialize it.
struct mm_struct *
mm_create(void)
{
    struct mm_struct *mm = kmalloc(sizeof(struct mm_struct));

    if (mm != NULL)
    {
        list_init(&(mm->mmap_list));
        mm->mmap_cache = NULL;
        mm->pgdir = NULL;
        mm->map_count = 0;

        mm->sm_priv = NULL;

        set_mm_count(mm, 0);
        lock_init(&(mm->mm_lock));
    }
    return mm;
}

// vma_create - alloc a vma_struct & initialize it. (addr range: vm_start~vm_end)
struct vma_struct *
vma_create(uintptr_t vm_start, uintptr_t vm_end, uint32_t vm_flags)
{
    struct vma_struct *vma = kmalloc(sizeof(struct vma_struct));

    if (vma != NULL)
    {
        vma->vm_start = vm_start;
        vma->vm_end = vm_end;
        vma->vm_flags = vm_flags;
    }
    return vma;
}

// find_vma - find a vma  (vma->vm_start <= addr <= vma_vm_end)
struct vma_struct *
find_vma(struct mm_struct *mm, uintptr_t addr)
{
    struct vma_struct *vma = NULL;
    if (mm != NULL)
    {
        vma = mm->mmap_cache;
        if (!(vma != NULL && vma->vm_start <= addr && vma->vm_end > addr))
        {
            bool found = 0;
            list_entry_t *list = &(mm->mmap_list), *le = list;
            while ((le = list_next(le)) != list)
            {
                vma = le2vma(le, list_link);
                if (vma->vm_start <= addr && addr < vma->vm_end)
                {
                    found = 1;
                    break;
                }
            }
            if (!found)
            {
                vma = NULL;
            }
        }
        if (vma != NULL)
        {
            mm->mmap_cache = vma;
        }
    }
    return vma;
}

// check_vma_overlap - check if vma1 overlaps vma2 ?
static inline void
check_vma_overlap(struct vma_struct *prev, struct vma_struct *next)
{
    assert(prev->vm_start < prev->vm_end);
    assert(prev->vm_end <= next->vm_start);
    assert(next->vm_start < next->vm_end);
}

// insert_vma_struct -insert vma in mm's list link
void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma)
{
    assert(vma->vm_start < vma->vm_end);
    list_entry_t *list = &(mm->mmap_list);
    list_entry_t *le_prev = list, *le_next;

    list_entry_t *le = list;
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *mmap_prev = le2vma(le, list_link);
        if (mmap_prev->vm_start > vma->vm_start)
        {
            break;
        }
        le_prev = le;
    }

    le_next = list_next(le_prev);

    /* check overlap */
    if (le_prev != list)
    {
        check_vma_overlap(le2vma(le_prev, list_link), vma);
    }
    if (le_next != list)
    {
        check_vma_overlap(vma, le2vma(le_next, list_link));
    }

    vma->vm_mm = mm;
    list_add_after(le_prev, &(vma->list_link));

    mm->map_count++;
}

// mm_destroy - free mm and mm internal fields
void mm_destroy(struct mm_struct *mm)
{
    assert(mm_count(mm) == 0);

    list_entry_t *list = &(mm->mmap_list), *le;
    while ((le = list_next(list)) != list)
    {
        list_del(le);
        kfree(le2vma(le, list_link)); // kfree vma
    }
    kfree(mm); // kfree mm
    mm = NULL;
}

int mm_map(struct mm_struct *mm, uintptr_t addr, size_t len, uint32_t vm_flags,
           struct vma_struct **vma_store)
{
    uintptr_t start = ROUNDDOWN(addr, PGSIZE), end = ROUNDUP(addr + len, PGSIZE);
    if (!USER_ACCESS(start, end))
    {
        return -E_INVAL;
    }

    assert(mm != NULL);

    int ret = -E_INVAL;

    struct vma_struct *vma;
    if ((vma = find_vma(mm, start)) != NULL && end > vma->vm_start)
    {
        goto out;
    }
    ret = -E_NO_MEM;

    if ((vma = vma_create(start, end, vm_flags)) == NULL)
    {
        goto out;
    }
    insert_vma_struct(mm, vma);
    if (vma_store != NULL)
    {
        *vma_store = vma;
    }
    ret = 0;

out:
    return ret;
}

//lab5  请补充你在lab5中的代码

// 按 VMA 粒度复制父进程地址空间。VMA 描述逻辑区间/权限，copy_range 才负责实际页表和物理页。
// LAB5 function3 (2412565): dup_mmap

int
dup_mmap(struct mm_struct *to, struct mm_struct *from) {
    assert(to != NULL && from != NULL);
    // 从父 VMA 链表尾部向前遍历。insert_vma_struct() 按虚拟地址顺序登记到子 mm 中。
    list_entry_t *list = &(from->mmap_list), *le = list;
    while ((le = list_prev(le)) != list) {
        struct vma_struct *vma, *nvma;
        vma = le2vma(le, list_link);
        // 创建独立 VMA 对象，起止地址与逻辑权限继承父进程，不能直接把父 VMA 指针挂到子链表。
        nvma = vma_create(vma->vm_start, vma->vm_end, vma->vm_flags);
        if (nvma == NULL) {
            return -E_NO_MEM;
        }

        insert_vma_struct(to, nvma);

        // 默认 LAB5_COW=1：子页表共享物理页；编译 COW=0 则立即复制物理页。
        // 无论哪种方式，普通 fork 均使用独立 mm、VMA 和页表。失败交给 copy_mm 统一清理。
        bool share = LAB5_COW;
        int ret = copy_range(to->pgdir, from->pgdir, vma->vm_start, vma->vm_end, share);
        if (ret != 0) return ret;
    }
    return 0;
}




// 只在没有其他进程持有此 mm 时撤销所有用户映射。
// 先释放数据页引用，再清理空的页表分支；根页表与 VMA 对象由外层分别释放。
void
exit_mmap(struct mm_struct *mm) {
    assert(mm != NULL && mm_count(mm) == 0);
    pde_t *pgdir = mm->pgdir;
    list_entry_t *list = &(mm->mmap_list), *le = list;
    while ((le = list_next(le)) != list) {
        struct vma_struct *vma = le2vma(le, list_link);
        unmap_range(pgdir, vma->vm_start, vma->vm_end);
    }
    // All data mappings have been removed. Also recover empty page-table
    // branches created before a failed page_insert.
    // 按整个用户范围清理，而不只看已有 VMA；也能回收 get_pte/page_insert 中途失败留下的空页表。
    exit_range(pgdir, USERBASE, USERTOP);
}

bool
copy_from_user(struct mm_struct *mm, void *dst, const void *src, size_t len, bool writable) {
    if (!user_mem_check(mm, (uintptr_t)src, len, writable)) return 0;
    if (mm == NULL) { memcpy(dst, src, len); return 1; }
    uintptr_t va = (uintptr_t)src;
    while (len != 0) {
        pte_t *pte = get_pte(mm->pgdir, va, 0);
        if (pte == NULL || !(*pte & PTE_V)) {
            if (do_pgfault(mm, CAUSE_LOAD_PAGE_FAULT, va) != 0) return 0;
            pte = get_pte(mm->pgdir, va, 0);
        }
        if (pte == NULL || (*pte & (PTE_V|PTE_U|PTE_R)) != (PTE_V|PTE_U|PTE_R)) return 0;
        size_t n = PGSIZE - PGOFF(va);
        if (n > len) n = len;
        memcpy(dst, (char *)page2kva(pte2page(*pte)) + PGOFF(va), n);
        va += n; dst = (char *)dst + n; len -= n;
    }
    return 1;
}

bool
copy_to_user(struct mm_struct *mm, void *dst, const void *src, size_t len) {
    if (!user_mem_check(mm, (uintptr_t)dst, len, 1)) return 0;
    if (mm == NULL) { memcpy(dst, src, len); return 1; }
    // 用户缓冲区可能跨越多个页面。逐页检查映射后再通过 page2kva 写入对应物理页。
    uintptr_t va = (uintptr_t)dst;
    while (len != 0) {
        pte_t *pte = get_pte(mm->pgdir, va, 0);
        // 合法 VMA 的 PTE 可能还未建立，也可能因 COW 临时失去 W。
        // 先执行写缺页处理，再重新取得 PTE，确保真正写入的是写入方自己的页面。
        if (pte == NULL || (*pte & (PTE_V|PTE_W)) != (PTE_V|PTE_W)) {
            if (do_pgfault(mm, CAUSE_STORE_PAGE_FAULT, va) != 0) return 0;
            pte = get_pte(mm->pgdir, va, 0);
        }
        // 故障处理后再次验证有效、用户可访问且可写。不能绕开页表权限直接用内核直映地址写共享页。
        if (pte == NULL || (*pte & (PTE_V|PTE_U|PTE_W)) != (PTE_V|PTE_U|PTE_W)) return 0;
        size_t n = PGSIZE - PGOFF(va);
        if (n > len) n = len;
        // n 不超过当前页剩余空间与待复制长度。当前页写完后再检查下一页。
        memcpy((char *)page2kva(pte2page(*pte)) + PGOFF(va), src, n);
        va += n; src = (const char *)src + n; len -= n;
    }
    return 1;
}

// vmm_init - initialize virtual memory management
//          - now just call check_vmm to check correctness of vmm
void vmm_init(void)
{
    check_vmm();
}

// check_vmm - check correctness of vmm
static void
check_vmm(void)
{
    // size_t nr_free_pages_store = nr_free_pages();

    check_vma_struct();
    // check_pgfault();

    cprintf("check_vmm() succeeded.\n");
}

static void
check_vma_struct(void)
{
    // size_t nr_free_pages_store = nr_free_pages();

    struct mm_struct *mm = mm_create();
    assert(mm != NULL);

    int step1 = 10, step2 = step1 * 10;

    int i;
    for (i = step1; i >= 1; i--)
    {
        struct vma_struct *vma = vma_create(i * 5, i * 5 + 2, 0);
        assert(vma != NULL);
        insert_vma_struct(mm, vma);
    }

    for (i = step1 + 1; i <= step2; i++)
    {
        struct vma_struct *vma = vma_create(i * 5, i * 5 + 2, 0);
        assert(vma != NULL);
        insert_vma_struct(mm, vma);
    }

    list_entry_t *le = list_next(&(mm->mmap_list));

    for (i = 1; i <= step2; i++)
    {
        assert(le != &(mm->mmap_list));
        struct vma_struct *mmap = le2vma(le, list_link);
        assert(mmap->vm_start == i * 5 && mmap->vm_end == i * 5 + 2);
        le = list_next(le);
    }

    for (i = 5; i <= 5 * step2; i += 5)
    {
        struct vma_struct *vma1 = find_vma(mm, i);
        assert(vma1 != NULL);
        struct vma_struct *vma2 = find_vma(mm, i + 1);
        assert(vma2 != NULL);
        struct vma_struct *vma3 = find_vma(mm, i + 2);
        assert(vma3 == NULL);
        struct vma_struct *vma4 = find_vma(mm, i + 3);
        assert(vma4 == NULL);
        struct vma_struct *vma5 = find_vma(mm, i + 4);
        assert(vma5 == NULL);

        assert(vma1->vm_start == i && vma1->vm_end == i + 2);
        assert(vma2->vm_start == i && vma2->vm_end == i + 2);
    }

    for (i = 4; i >= 0; i--)
    {
        struct vma_struct *vma_below_5 = find_vma(mm, i);
        if (vma_below_5 != NULL)
        {
            cprintf("vma_below_5: i %x, start %x, end %x\n", i, vma_below_5->vm_start, vma_below_5->vm_end);
        }
        assert(vma_below_5 == NULL);
    }

    mm_destroy(mm);

    cprintf("check_vma_struct() succeeded!\n");
}
bool
user_mem_check(struct mm_struct *mm, uintptr_t addr, size_t len, bool write) {
    // 先检查空区间和 addr+len 溢出，再逐 VMA 验证整个用户地址范围及读写权限。
    if (len == 0 || len > (uintptr_t)-1 - addr) return 0;
    if (mm != NULL) {
        if (!USER_ACCESS(addr, addr + len)) {
            return 0;
        }
        struct vma_struct *vma;
        uintptr_t start = addr, end = addr + len;
        while (start < end) {
            if ((vma = find_vma(mm, start)) == NULL || start < vma->vm_start) {
                return 0;
            }
            // VMA 的逻辑写权限与 PTE_W 不同：COW 页的 VMA 仍允许写，实际写前需先解决 COW。
            if (!(vma->vm_flags & ((write) ? VM_WRITE : VM_READ))) {
                return 0;
            }
            // 栈最低一页作为保护页，不允许通过用户写入接口访问。
            if (write && (vma->vm_flags & VM_STACK)) {
                if (start < vma->vm_start + PGSIZE) { //check stack start & size
                    return 0;
                }
            }
            start = vma->vm_end;
        }
        return 1;
    }
    return KERN_ACCESS(addr, addr + len);
}

volatile unsigned int pgfault_num=0;
// LAB5 Challenge (2412565): validate the current mapping, not a stale snapshot.
// Called with local interrupts disabled; this lab runs on one hart.
static pte_t *
cow_write_pte(struct mm_struct *mm, uintptr_t addr) {
    struct vma_struct *vma = find_vma(mm, addr);
    pte_t *ptep = get_pte(mm->pgdir, addr, 0);
    if (vma == NULL || addr < vma->vm_start || addr >= vma->vm_end ||
        !(vma->vm_flags & VM_WRITE) || ptep == NULL ||
        (*ptep & (PTE_V|PTE_U|PTE_COW|PTE_W|PTE_R)) !=
        (PTE_V|PTE_U|PTE_COW|PTE_R)) return NULL;
    if (page_ref(pte2page(*ptep)) <= 0) return NULL;
    return ptep;
}

// 提交前重新查询 VMA 与 PTE，并核对物理页身份和权限。
// 检查及提交均在同一个单核临界区内。失败时由调用者释放尚未映射的新页。
static int
cow_commit_copy(struct mm_struct *mm, uintptr_t addr, pte_t expected,
                struct Page *newpage) {
    pte_t *ptep = cow_write_pte(mm, addr);
    if (ptep == NULL || *ptep != expected) return -E_INVAL;
    return page_insert(mm->pgdir, newpage, addr, (expected & PTE_USER) | PTE_W);
}

// COW 状态转换：私有可写 -> fork 共享只读并标记 COW -> 写缺页。
// 若 page_ref>1，复制新页并替换写入方映射；若 page_ref==1，原地恢复 W。
// 真正的只读页没有 PTE_COW，也没有合法 VMA 写权限，不能借缺页变为可写。
// LAB5 Challenge (2412565): resolve COW write faults
static int
cow_resolve_write(struct mm_struct *mm, uintptr_t addr, bool force_oom) {
    bool flag;
    // 在单 hart 环境中关中断，保护读取旧 PTE、检查引用、复制页面与提交新映射这一过程。
    // force_oom 是自检用的分配失败开关，正常缺页传 0。
    local_intr_save(flag);
    int ret = -E_INVAL;
    pte_t *ptep = cow_write_pte(mm, addr);
    if (ptep == NULL) goto out;
    // 保存检查过的旧 PTE，取得源物理页。有效映射必须持有至少一个物理页引用。
    pte_t old = *ptep;
    struct Page *page = pte2page(old);
    assert(page_ref(page) > 0);
    if (page_ref(page) == 1) {
        // 独占优化：只有自己使用原物理页时直接置 W、清 COW。无需分配新页，引用计数不变。
        *ptep = (old | PTE_W) & ~PTE_COW;
        tlb_invalidate(mm->pgdir, addr);
        ret = 0;
        goto out;
    }
    // 仍有其他共享者时，申请私有数据页。分配失败返回 -E_NO_MEM，不修改旧 PTE 或引用计数。
    struct Page *newpage = force_oom ? NULL : alloc_page();
    if (newpage == NULL) { ret = -E_NO_MEM; goto out; }
    // 复制整页原有内容，使写入方先看到相同的数据，再在自己的页上重试原写指令。
    memcpy(page2kva(newpage), page2kva(page), PGSIZE);
    // The interrupt-protected single-hart operation keeps the source alive.
    // Revalidate before replacing; failure preserves old content and mapping.
    // 提交之前再次确认旧映射仍是之前检查的 PTE，若不一致就释放新页并放弃此次更新。
    // 单核关中断与再次校验体现了状态检查和提交一致性的设计思路；多核仍需要锁和跨核 TLB 同步。
    // 新映射继承用户权限并恢复 W，不再保留 PTE_COW。page_insert 管理引用和 TLB。
    ret = cow_commit_copy(mm, addr, old, newpage);
    if (ret != 0) free_page(newpage);
// 所有正常或错误路径都经 out 恢复进入临界区前的中断状态。
out:
    local_intr_restore(flag);
    return ret;
}

// 缺页处理并不等于 COW。先检查地址和 VMA 权限，再区分尚未分配的页、COW 写保护和其他非法访问。
// 成功处理后保留原 epc，让 CPU 重新执行产生缺页的指令。
int
do_pgfault(struct mm_struct *mm, uint_t error_code, uintptr_t addr) {
    if (mm == NULL || mm->pgdir == NULL) return -E_INVAL;
    struct vma_struct *vma = find_vma(mm, addr);
    pgfault_num++;
    if (vma == NULL || addr < vma->vm_start || addr >= vma->vm_end)
        return -E_INVAL;
    // 根据异常原因区分写内存、取指、读内存，再检查 VMA 是否允许相应操作。
    bool write = error_code == CAUSE_STORE_PAGE_FAULT;
    bool exec = error_code == CAUSE_FETCH_PAGE_FAULT;
    if (write ? !(vma->vm_flags & VM_WRITE) :
        (exec ? !(vma->vm_flags & VM_EXEC) : !(vma->vm_flags & VM_READ)))
        return -E_INVAL;
    // 即使栈 VMA 覆盖该地址，最底部保护页仍不允许被按需映射。
    if ((vma->vm_flags & VM_STACK) && addr < vma->vm_start + PGSIZE)
        return -E_INVAL;
    uint32_t perm = PTE_U | PTE_V;
    if (vma->vm_flags & VM_READ) perm |= PTE_R;
    if (vma->vm_flags & VM_WRITE) perm |= PTE_R | PTE_W;
    if (vma->vm_flags & VM_EXEC) perm |= PTE_X;
    // 页故障地址可能位于页内任意位置；按页对齐后找到或创建末级 PTE 所在的页表。
    addr = ROUNDDOWN(addr, PGSIZE);
    pte_t *ptep = get_pte(mm->pgdir, addr, 1);
    if (ptep == NULL) return -E_NO_MEM;
    // 情况一：合法 VMA 中尚未分配的页面。申请物理页并清零建立映射，例如用户栈按需增长。
    if (*ptep == 0) {
        struct Page *page = pgdir_alloc_page(mm->pgdir, addr, perm);
        if (page == NULL) return -E_NO_MEM;
        memset(page2kva(page), 0, PGSIZE);
        return 0;
    }
    // 情况二：页面已经驻留，写入因 COW 保护失败。只允许合法的 COW 写故障进入专门处理函数。
    // 情况三：其他权限冲突、非驻留的非零 PTE 等均返回错误；本实验不支持换出页处理。
    // A present page with an incompatible permission is not a swap entry.
    if (*ptep & PTE_V) {
        // LAB5 Challenge (2412565): handle write-protected COW pages
        if (write && (*ptep & PTE_COW))
            return cow_resolve_write(mm, addr, 0);
        return -E_INVAL;
    }
    return -E_INVAL;
}

#if LAB5_COW
// LAB5 Challenge (2412565): deterministic stale-mapping regression.
// 只在 cow_selftest 的临时页表中模拟两个阶段之间的状态变化。
// 不改变实际用户进程的映射，也不开放测试接口给用户程序。
static void
cow_stale_mapping_selftest(struct mm_struct *a, struct mm_struct *b,
                           uintptr_t va) {
    size_t initial = nr_free_pages();
    bool flag;
    local_intr_save(flag);
    struct Page *first = alloc_page(), *replacement = alloc_page();
    struct Page *candidate = alloc_page();
    assert(first != NULL && replacement != NULL && candidate != NULL);
    memset(page2kva(first), 0, PGSIZE);
    memset(page2kva(replacement), 0, PGSIZE);
    *(int *)page2kva(first) = 17;
    *(int *)page2kva(replacement) = 59;

    // T0: 两个独立的临时 mm 指向同一个 COW 页，第一次权限检查成立。
    assert(page_insert(a->pgdir, first, va, PTE_U|PTE_R|PTE_COW) == 0);
    assert(page_insert(b->pgdir, first, va, PTE_U|PTE_R|PTE_COW) == 0);
    pte_t *p = cow_write_pte(a, va);
    assert(p != NULL && page_ref(first) == 2);
    pte_t snapshot = *p;
    bool checked = p != NULL;
    memcpy(page2kva(candidate), page2kva(first), PGSIZE);

    // T1: 在测试页表中替换映射，模拟原检查结果过期。
    // 新映射仍符合 COW 权限，所以只检查权限位不足以识别身份变化。
    assert(page_insert(a->pgdir, replacement, va, PTE_U|PTE_R|PTE_COW) == 0);
    pte_t live = *get_pte(a->pgdir, va, 0);
    assert(checked && live != snapshot && cow_write_pte(a, va) != NULL);
    // cached checked 仍为真，但真实提交函数必须拒绝旧快照。
    assert(cow_commit_copy(a, va, snapshot, candidate) == -E_INVAL);
    assert(*get_pte(a->pgdir, va, 0) == live);
    assert(page_ref(first) == 1 && page_ref(replacement) == 1);
    assert(page_ref(candidate) == 0);
    assert(*(int *)page2kva(first) == 17 && *(int *)page2kva(replacement) == 59);

    // T2: PTE 未变，但 VMA 逻辑写权限已撤销。提交前应重新检查 VMA。
    struct vma_struct *vma = find_vma(a, va);
    assert(vma != NULL && (vma->vm_flags & VM_WRITE));
    uint32_t flags = vma->vm_flags;
    vma->vm_flags &= ~VM_WRITE;
    assert(*get_pte(a->pgdir, va, 0) == live);
    assert(cow_commit_copy(a, va, live, candidate) == -E_INVAL);
    assert(*get_pte(a->pgdir, va, 0) == live);
    assert(*(int *)page2kva(replacement) == 59 && page_ref(replacement) == 1);
    assert(page_ref(candidate) == 0);
    vma->vm_flags = flags;

    // T3: 映射撤销后，即使曾经检查成功也不得继续提交。
    page_remove(a->pgdir, va);
    assert(get_page(a->pgdir, va, NULL) == NULL);
    assert(cow_commit_copy(a, va, live, candidate) == -E_INVAL);
    assert(get_page(a->pgdir, va, NULL) == NULL && page_ref(candidate) == 0);
    assert(page_ref(first) == 1 && *(int *)page2kva(first) == 17);
    free_page(candidate);
    exit_mmap(a);
    exit_mmap(b);
    assert(nr_free_pages() == initial);
    local_intr_restore(flag);
    cprintf("COW stale mapping selftest pass: replaced revoked unmapped reclaim\n");
}
#endif

// 内核自检直接检查物理页身份、权限位、引用计数和空闲页数量，而不仅靠用户变量的结果判断。
// 在同一次自检中对照 copy_range 的 share=0 立即复制与 share=1 共享，再覆盖多引用写分裂、独占优化、OOM 与只读拒绝。
// LAB5 Challenge (2412565): COW self-test
void
cow_selftest(void) {
#if LAB5_COW
    size_t initial = nr_free_pages();
    unsigned int saved_faults = pgfault_num;
    // 三个临时 mm 模拟多个地址空间，各有独立根页表和两个 VMA。测试对象不挂入实际 PCB。
    struct mm_struct m[3];
    struct vma_struct v[3][2];
    struct Page *roots[3];
    const uintptr_t va = UTEXT;
    memset(m, 0, sizeof(m));
    memset(v, 0, sizeof(v));
    for (int i = 0; i < 3; ++i) {
        roots[i] = alloc_page();
        assert(roots[i] != NULL);
        m[i].pgdir = page2kva(roots[i]);
        memset(m[i].pgdir, 0, PGSIZE);
        list_init(&m[i].mmap_list);
        for (int j = 0; j < 2; ++j) {
            v[i][j].vm_start = va + j * PGSIZE;
            v[i][j].vm_end = v[i][j].vm_start + PGSIZE;
            v[i][j].vm_flags = VM_READ | (j == 0 ? VM_WRITE : 0);
            insert_vma_struct(&m[i], &v[i][j]);
        }
    }
    // 准备两张数据页：va 对应可写页，初值 17；va+PGSIZE 对应真正只读页。
    struct Page *data = alloc_page(), *ro = alloc_page();
    assert(data != NULL && ro != NULL);
    memset(page2kva(data), 0, PGSIZE); memset(page2kva(ro), 0, PGSIZE);
    *(int *)page2kva(data) = 17;
    assert(page_insert(m[0].pgdir, data, va, PTE_U|PTE_R|PTE_W) == 0);
    assert(page_insert(m[0].pgdir, ro, va+PGSIZE, PTE_U|PTE_R) == 0);
    size_t before = nr_free_pages();
    // 对照组：普通复制需要两张新数据页和下级页表。检查物理页确实不同，撤销后空闲页数恢复。
    assert(copy_range(m[1].pgdir, m[0].pgdir, va, va+2*PGSIZE, 0) == 0);
    size_t eager = before - nr_free_pages();
    assert(get_page(m[1].pgdir, va, NULL) != data);
    exit_mmap(&m[1]);
    assert(nr_free_pages() == before);
    // COW 组：只建立子页表，数据页共享。与普通复制相比少申请两张数据页。
    assert(copy_range(m[1].pgdir, m[0].pgdir, va, va+2*PGSIZE, 1) == 0);
    size_t shared = before - nr_free_pages();
    assert(eager == shared + 2);
    assert(copy_range(m[2].pgdir, m[0].pgdir, va, va+2*PGSIZE, 1) == 0);
    // 三个 mm 分别映射两张源页，因此每页引用数应为 3。可写源页被降为 COW，真正只读页不设 COW。
    assert(page_ref(data) == 3 && page_ref(ro) == 3);
    for (int i = 0; i < 3; ++i) {
        pte_t *p = get_pte(m[i].pgdir, va, 0);
        assert(pte2page(*p) == data && (*p & PTE_COW) && !(*p & PTE_W));
        p = get_pte(m[i].pgdir, va+PGSIZE, 0);
        assert(pte2page(*p) == ro && !(*p & (PTE_COW|PTE_W)));
    }
    pte_t old = *get_pte(m[1].pgdir, va, 0);
    before = nr_free_pages();
    // 模拟写分裂时内存不足，确认旧 PTE、原页引用计数与空闲页数都未改变。
    assert(cow_resolve_write(&m[1], va, 1) == -E_NO_MEM);
    assert(*get_pte(m[1].pgdir, va, 0) == old && page_ref(data) == 3);
    assert(nr_free_pages() == before);
    // Kernel-to-user write must also split a shared COW page.
    // 内核向用户地址写入 93：必须触发 COW 分裂，不能直接修改其他 mm 共享的值 17。
    int changed = 93;
    assert(copy_to_user(&m[1], (void *)va, &changed, sizeof(changed)));
    struct Page *copy = get_page(m[1].pgdir, va, NULL);
    assert(copy != data && *(int *)page2kva(copy) == 93);
    assert(*(int *)page2kva(data) == 17 && page_ref(data) == 2);
    // 多引用分裂应只新增一张数据页。页表原本已存在，不需要再分配下级页表。
    size_t split = before - nr_free_pages();
    assert(split == 1);
    // 尝试写真正只读的页，应该拒绝而不是通过 COW 恢复 W。
    assert(do_pgfault(&m[1], CAUSE_STORE_PAGE_FAULT, va+PGSIZE) == -E_INVAL);
    // 移除第三个地址空间的映射后，原可写页只剩 m[0] 的引用。
    exit_mmap(&m[2]);
    assert(page_ref(data) == 1);
    before = nr_free_pages();
    // 独占 COW 页再写，直接恢复 W：物理页身份不变、空闲页数量不变，新增数据页为 0。
    assert(do_pgfault(&m[0], CAUSE_STORE_PAGE_FAULT, va) == 0);
    assert(nr_free_pages() == before && get_page(m[0].pgdir, va, NULL) == data);
    assert((*get_pte(m[0].pgdir, va, 0) & (PTE_W|PTE_COW)) == PTE_W);
    // 最后撤销所有测试映射并释放根页表。空闲页总数必须恢复到自检前的初值。
    exit_mmap(&m[0]); exit_mmap(&m[1]);
    // 在已经清空的临时页表上运行独立的映射一致性回归。
    cow_stale_mapping_selftest(&m[0], &m[1], va);
    for (int i = 0; i < 3; ++i) free_page(roots[i]);
    assert(nr_free_pages() == initial);
    pgfault_num = saved_faults;
    cprintf("COW page accounting: eager=%d shared=%d split=%d sole=0\n",
            (int)eager, (int)shared, (int)split);
    cprintf("COW selftest pass: identity refs OOM readonly kernel-write reclaim\n");
#endif
}
