#include <vmm.h>
#include <sync.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include <error.h>
#include <pmm.h>
#include <riscv.h>
#include <swap.h>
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
static void check_pgfault(void);

// mm_create -  alloc a mm_struct & initialize it.
struct mm_struct *
mm_create(void) {
    struct mm_struct *mm = kmalloc(sizeof(struct mm_struct));

    if (mm != NULL) {
        list_init(&(mm->mmap_list));
        mm->mmap_cache = NULL;
        mm->pgdir = NULL;
        mm->map_count = 0;

        if (swap_init_ok) swap_init_mm(mm);
        else mm->sm_priv = NULL;
        
        set_mm_count(mm, 0);
        lock_init(&(mm->mm_lock));
    }    
    return mm;
}

// vma_create - alloc a vma_struct & initialize it. (addr range: vm_start~vm_end)
struct vma_struct *
vma_create(uintptr_t vm_start, uintptr_t vm_end, uint32_t vm_flags) {
    struct vma_struct *vma = kmalloc(sizeof(struct vma_struct));

    if (vma != NULL) {
        vma->vm_start = vm_start;
        vma->vm_end = vm_end;
        vma->vm_flags = vm_flags;
    }
    return vma;
}


// find_vma - find a vma  (vma->vm_start <= addr <= vma_vm_end)
struct vma_struct *
find_vma(struct mm_struct *mm, uintptr_t addr) {
    struct vma_struct *vma = NULL;
    if (mm != NULL) {
        vma = mm->mmap_cache;
        if (!(vma != NULL && vma->vm_start <= addr && vma->vm_end > addr)) {
                bool found = 0;
                list_entry_t *list = &(mm->mmap_list), *le = list;
                while ((le = list_next(le)) != list) {
                    vma = le2vma(le, list_link);
                    if (vma->vm_start<=addr && addr < vma->vm_end) {
                        found = 1;
                        break;
                    }
                }
                if (!found) {
                    vma = NULL;
                }
        }
        if (vma != NULL) {
            mm->mmap_cache = vma;
        }
    }
    return vma;
}


// check_vma_overlap - check if vma1 overlaps vma2 ?
static inline void
check_vma_overlap(struct vma_struct *prev, struct vma_struct *next) {
    assert(prev->vm_start < prev->vm_end);
    assert(prev->vm_end <= next->vm_start);
    assert(next->vm_start < next->vm_end);
}


// insert_vma_struct -insert vma in mm's list link
void
insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma) {
    assert(vma->vm_start < vma->vm_end);
    list_entry_t *list = &(mm->mmap_list);
    list_entry_t *le_prev = list, *le_next;

        list_entry_t *le = list;
        while ((le = list_next(le)) != list) {
            struct vma_struct *mmap_prev = le2vma(le, list_link);
            if (mmap_prev->vm_start > vma->vm_start) {
                break;
            }
            le_prev = le;
        }

    le_next = list_next(le_prev);

    /* check overlap */
    if (le_prev != list) {
        check_vma_overlap(le2vma(le_prev, list_link), vma);
    }
    if (le_next != list) {
        check_vma_overlap(vma, le2vma(le_next, list_link));
    }

    vma->vm_mm = mm;
    list_add_after(le_prev, &(vma->list_link));

    mm->map_count ++;
}

// mm_destroy - free mm and mm internal fields
void
mm_destroy(struct mm_struct *mm) {
    assert(mm_count(mm) == 0);

    list_entry_t *list = &(mm->mmap_list), *le;
    while ((le = list_next(list)) != list) {
        list_del(le);
        kfree(le2vma(le, list_link));  //kfree vma        
    }
    kfree(mm); //kfree mm
    mm=NULL;
}

int
mm_map(struct mm_struct *mm, uintptr_t addr, size_t len, uint32_t vm_flags,
       struct vma_struct **vma_store) {
    uintptr_t start = ROUNDDOWN(addr, PGSIZE), end = ROUNDUP(addr + len, PGSIZE);
    if (!USER_ACCESS(start, end)) {
        return -E_INVAL;
    }

    assert(mm != NULL);

    int ret = -E_INVAL;

    struct vma_struct *vma;
    if ((vma = find_vma(mm, start)) != NULL && end > vma->vm_start) {
        goto out;
    }
    ret = -E_NO_MEM;

    if ((vma = vma_create(start, end, vm_flags)) == NULL) {
        goto out;
    }
    insert_vma_struct(mm, vma);
    if (vma_store != NULL) {
        *vma_store = vma;
    }
    ret = 0;

out:
    return ret;
}

int
dup_mmap(struct mm_struct *to, struct mm_struct *from) {
    assert(to != NULL && from != NULL);
    list_entry_t *list = &(from->mmap_list), *le = list;
    while ((le = list_prev(le)) != list) {
        struct vma_struct *vma, *nvma;
        vma = le2vma(le, list_link);
        nvma = vma_create(vma->vm_start, vma->vm_end, vma->vm_flags);
        if (nvma == NULL) {
            return -E_NO_MEM;
        }

        insert_vma_struct(to, nvma);

        bool share = LAB5_COW;
        int ret = copy_range(to->pgdir, from->pgdir, vma->vm_start, vma->vm_end, share);
        if (ret != 0) return ret;
    }
    return 0;
}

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
    uintptr_t va = (uintptr_t)dst;
    while (len != 0) {
        pte_t *pte = get_pte(mm->pgdir, va, 0);
        if (pte == NULL || (*pte & (PTE_V|PTE_W)) != (PTE_V|PTE_W)) {
            if (do_pgfault(mm, CAUSE_STORE_PAGE_FAULT, va) != 0) return 0;
            pte = get_pte(mm->pgdir, va, 0);
        }
        if (pte == NULL || (*pte & (PTE_V|PTE_U|PTE_W)) != (PTE_V|PTE_U|PTE_W)) return 0;
        size_t n = PGSIZE - PGOFF(va);
        if (n > len) n = len;
        memcpy((char *)page2kva(pte2page(*pte)) + PGOFF(va), src, n);
        va += n; src = (const char *)src + n; len -= n;
    }
    return 1;
}

// vmm_init - initialize virtual memory management
//          - now just call check_vmm to check correctness of vmm
void
vmm_init(void) {
    check_vmm();
}

// check_vmm - check correctness of vmm
static void
check_vmm(void) {
    // size_t nr_free_pages_store = nr_free_pages();
    
    check_vma_struct();
    check_pgfault();

    cprintf("check_vmm() succeeded.\n");
}

static void
check_vma_struct(void) {
    // size_t nr_free_pages_store = nr_free_pages();

    struct mm_struct *mm = mm_create();
    assert(mm != NULL);

    int step1 = 10, step2 = step1 * 10;

    int i;
    for (i = step1; i >= 1; i --) {
        struct vma_struct *vma = vma_create(i * 5, i * 5 + 2, 0);
        assert(vma != NULL);
        insert_vma_struct(mm, vma);
    }

    for (i = step1 + 1; i <= step2; i ++) {
        struct vma_struct *vma = vma_create(i * 5, i * 5 + 2, 0);
        assert(vma != NULL);
        insert_vma_struct(mm, vma);
    }

    list_entry_t *le = list_next(&(mm->mmap_list));

    for (i = 1; i <= step2; i ++) {
        assert(le != &(mm->mmap_list));
        struct vma_struct *mmap = le2vma(le, list_link);
        assert(mmap->vm_start == i * 5 && mmap->vm_end == i * 5 + 2);
        le = list_next(le);
    }

    for (i = 5; i <= 5 * step2; i +=5) {
        struct vma_struct *vma1 = find_vma(mm, i);
        assert(vma1 != NULL);
        struct vma_struct *vma2 = find_vma(mm, i+1);
        assert(vma2 != NULL);
        struct vma_struct *vma3 = find_vma(mm, i+2);
        assert(vma3 == NULL);
        struct vma_struct *vma4 = find_vma(mm, i+3);
        assert(vma4 == NULL);
        struct vma_struct *vma5 = find_vma(mm, i+4);
        assert(vma5 == NULL);

        assert(vma1->vm_start == i  && vma1->vm_end == i  + 2);
        assert(vma2->vm_start == i  && vma2->vm_end == i  + 2);
    }

    for (i =4; i>=0; i--) {
        struct vma_struct *vma_below_5= find_vma(mm,i);
        if (vma_below_5 != NULL ) {
           cprintf("vma_below_5: i %x, start %x, end %x\n",i, vma_below_5->vm_start, vma_below_5->vm_end); 
        }
        assert(vma_below_5 == NULL);
    }

    mm_destroy(mm);

    cprintf("check_vma_struct() succeeded!\n");
}

struct mm_struct *check_mm_struct;

// check_pgfault - check correctness of pgfault handler
static void
check_pgfault(void) {
    size_t nr_free_pages_store = nr_free_pages();

    check_mm_struct = mm_create();
    assert(check_mm_struct != NULL);

    struct mm_struct *mm = check_mm_struct;
    pde_t *pgdir = mm->pgdir = boot_pgdir;
    assert(pgdir[0] == 0);

    struct vma_struct *vma = vma_create(0, PTSIZE, VM_WRITE);
    assert(vma != NULL);

    insert_vma_struct(mm, vma);

    uintptr_t addr = 0x100;
    assert(find_vma(mm, addr) == vma);

    int i, sum = 0;

    for (i = 0; i < 100; i ++) {
        *(char *)(addr + i) = i;
        sum += i;
    }
    for (i = 0; i < 100; i ++) {
        sum -= *(char *)(addr + i);
    }

    assert(sum == 0);

    page_remove(pgdir, ROUNDDOWN(addr, PGSIZE));
    free_page(pde2page(pgdir[0]));
    pgdir[0] = 0;

    mm->pgdir = NULL;
    mm_destroy(mm);
    check_mm_struct = NULL;
    nr_free_pages_store--; // szx : 三级页表

    assert(nr_free_pages_store == nr_free_pages());

    cprintf("check_pgfault() succeeded!\n");
}
//page fault number
volatile unsigned int pgfault_num=0;

/* do_pgfault - interrupt handler to process the page fault execption
 * @mm         : the control struct for a set of vma using the same PDT
 * @error_code : the error code recorded in trapframe->tf_err which is setted by x86 hardware
 * @addr       : the addr which causes a memory access exception, (the contents of the CR2 register)
 *
 * CALL GRAPH: trap--> trap_dispatch-->pgfault_handler-->do_pgfault
 * The processor provides ucore's do_pgfault function with two items of information to aid in diagnosing
 * the exception and recovering from it.
 *   (1) The contents of the CR2 register. The processor loads the CR2 register with the
 *       32-bit linear address that generated the exception. The do_pgfault fun can
 *       use this address to locate the corresponding page directory and page-table
 *       entries.
 *   (2) An error code on the kernel stack. The error code for a page fault has a format different from
 *       that for other exceptions. The error code tells the exception handler three things:
 *         -- The P flag   (bit 0) indicates whether the exception was due to a not-present page (0)
 *            or to either an access rights violation or the use of a reserved bit (1).
 *         -- The W/R flag (bit 1) indicates whether the memory access that caused the exception
 *            was a read (0) or write (1).
 *         -- The U/S flag (bit 2) indicates whether the processor was executing at user mode (1)
 *            or supervisor mode (0) at the time of the exception.
 */
// LAB5 COW: called only for a logically writable user mapping.
// Test-only allocation failure is passed explicitly by the local self-test.
static int
cow_resolve_write(struct mm_struct *mm, uintptr_t addr, bool force_oom) {
    bool flag;
    local_intr_save(flag);
    int ret = -E_INVAL;
    struct vma_struct *vma = find_vma(mm, addr);
    pte_t *ptep = get_pte(mm->pgdir, addr, 0);
    if (vma == NULL || addr < vma->vm_start || addr >= vma->vm_end ||
        !(vma->vm_flags & VM_WRITE) || ptep == NULL ||
        (*ptep & (PTE_V|PTE_U|PTE_COW|PTE_W|PTE_R)) !=
        (PTE_V|PTE_U|PTE_COW|PTE_R)) goto out;
    pte_t old = *ptep;
    struct Page *page = pte2page(old);
    assert(page_ref(page) > 0);
    if (page_ref(page) == 1) {
        *ptep = (old | PTE_W) & ~PTE_COW;
        tlb_invalidate(mm->pgdir, addr);
        ret = 0;
        goto out;
    }
    struct Page *newpage = force_oom ? NULL : alloc_page();
    if (newpage == NULL) { ret = -E_NO_MEM; goto out; }
    memcpy(page2kva(newpage), page2kva(page), PGSIZE);
    // The interrupt-protected single-hart operation keeps the source alive.
    // Revalidate before replacing; failure preserves old content and mapping.
    if (*ptep != old) { free_page(newpage); goto out; }
    ret = page_insert(mm->pgdir, newpage, addr, (old & PTE_USER) | PTE_W);
    if (ret != 0) free_page(newpage);
out:
    local_intr_restore(flag);
    return ret;
}

int
do_pgfault(struct mm_struct *mm, uint_t error_code, uintptr_t addr) {
    if (mm == NULL || mm->pgdir == NULL) return -E_INVAL;
    struct vma_struct *vma = find_vma(mm, addr);
    pgfault_num++;
    if (vma == NULL || addr < vma->vm_start || addr >= vma->vm_end)
        return -E_INVAL;
    bool write = error_code == CAUSE_STORE_PAGE_FAULT;
    bool exec = error_code == CAUSE_FETCH_PAGE_FAULT;
    if (write ? !(vma->vm_flags & VM_WRITE) :
        (exec ? !(vma->vm_flags & VM_EXEC) : !(vma->vm_flags & VM_READ)))
        return -E_INVAL;
    if ((vma->vm_flags & VM_STACK) && addr < vma->vm_start + PGSIZE)
        return -E_INVAL;
    uint32_t perm = PTE_U | PTE_V;
    if (vma->vm_flags & VM_READ) perm |= PTE_R;
    if (vma->vm_flags & VM_WRITE) perm |= PTE_R | PTE_W;
    if (vma->vm_flags & VM_EXEC) perm |= PTE_X;
    addr = ROUNDDOWN(addr, PGSIZE);
    pte_t *ptep = get_pte(mm->pgdir, addr, 1);
    if (ptep == NULL) return -E_NO_MEM;
    if (*ptep == 0) {
        struct Page *page = pgdir_alloc_page(mm->pgdir, addr, perm);
        if (page == NULL) return -E_NO_MEM;
        memset(page2kva(page), 0, PGSIZE);
        return 0;
    }
    // A present page with an incompatible permission is not a swap entry.
    if (*ptep & PTE_V) {
        if (write && (*ptep & PTE_COW))
            return cow_resolve_write(mm, addr, 0);
        return -E_INVAL;
    }
    // The original FIFO backend is retained for its single-mm lab self-test.
    if (!swap_init_ok || mm != check_mm_struct) return -E_UNIMP;
    struct Page *page = NULL;
    int ret = swap_in(mm, addr, &page);
    if (ret != 0) return ret;
    ret = page_insert(mm->pgdir, page, addr, perm);
    if (ret != 0) { free_page(page); return ret; }
    swap_map_swappable(mm, addr, page, 1);
    page->pra_vaddr = addr;
    return 0;
}

bool
user_mem_check(struct mm_struct *mm, uintptr_t addr, size_t len, bool write) {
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
            if (!(vma->vm_flags & ((write) ? VM_WRITE : VM_READ))) {
                return 0;
            }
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


// Real kernel checks of page identity, flags, references and resource balance.
// Runs before init's user process is created. No user state is altered.
void
cow_selftest(void) {
#if LAB5_COW
    size_t initial = nr_free_pages();
    unsigned int saved_faults = pgfault_num;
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
    struct Page *data = alloc_page(), *ro = alloc_page();
    assert(data != NULL && ro != NULL);
    memset(page2kva(data), 0, PGSIZE); memset(page2kva(ro), 0, PGSIZE);
    *(int *)page2kva(data) = 17;
    assert(page_insert(m[0].pgdir, data, va, PTE_U|PTE_R|PTE_W) == 0);
    assert(page_insert(m[0].pgdir, ro, va+PGSIZE, PTE_U|PTE_R) == 0);
    size_t before = nr_free_pages();
    assert(copy_range(m[1].pgdir, m[0].pgdir, va, va+2*PGSIZE, 0) == 0);
    size_t eager = before - nr_free_pages();
    assert(get_page(m[1].pgdir, va, NULL) != data);
    exit_mmap(&m[1]);
    assert(nr_free_pages() == before);
    assert(copy_range(m[1].pgdir, m[0].pgdir, va, va+2*PGSIZE, 1) == 0);
    size_t shared = before - nr_free_pages();
    assert(eager == shared + 2);
    assert(copy_range(m[2].pgdir, m[0].pgdir, va, va+2*PGSIZE, 1) == 0);
    assert(page_ref(data) == 3 && page_ref(ro) == 3);
    for (int i = 0; i < 3; ++i) {
        pte_t *p = get_pte(m[i].pgdir, va, 0);
        assert(pte2page(*p) == data && (*p & PTE_COW) && !(*p & PTE_W));
        p = get_pte(m[i].pgdir, va+PGSIZE, 0);
        assert(pte2page(*p) == ro && !(*p & (PTE_COW|PTE_W)));
    }
    pte_t old = *get_pte(m[1].pgdir, va, 0);
    before = nr_free_pages();
    assert(cow_resolve_write(&m[1], va, 1) == -E_NO_MEM);
    assert(*get_pte(m[1].pgdir, va, 0) == old && page_ref(data) == 3);
    assert(nr_free_pages() == before);
    // Kernel-to-user write must also split a shared COW page.
    int changed = 93;
    assert(copy_to_user(&m[1], (void *)va, &changed, sizeof(changed)));
    struct Page *copy = get_page(m[1].pgdir, va, NULL);
    assert(copy != data && *(int *)page2kva(copy) == 93);
    assert(*(int *)page2kva(data) == 17 && page_ref(data) == 2);
    size_t split = before - nr_free_pages();
    assert(split == 1);
    assert(do_pgfault(&m[1], CAUSE_STORE_PAGE_FAULT, va+PGSIZE) == -E_INVAL);
    exit_mmap(&m[2]);
    assert(page_ref(data) == 1);
    before = nr_free_pages();
    assert(do_pgfault(&m[0], CAUSE_STORE_PAGE_FAULT, va) == 0);
    assert(nr_free_pages() == before && get_page(m[0].pgdir, va, NULL) == data);
    assert((*get_pte(m[0].pgdir, va, 0) & (PTE_W|PTE_COW)) == PTE_W);
    exit_mmap(&m[0]); exit_mmap(&m[1]);
    for (int i = 0; i < 3; ++i) free_page(roots[i]);
    assert(nr_free_pages() == initial);
    pgfault_num = saved_faults;
    cprintf("COW page accounting: eager=%d shared=%d split=%d sole=0\n",
            (int)eager, (int)shared, (int)split);
    cprintf("COW selftest pass: identity refs OOM readonly kernel-write reclaim\n");
#endif
}
