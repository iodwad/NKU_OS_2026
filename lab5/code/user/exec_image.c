#include <ulib.h>
#include <stdio.h>
#include <elf.h>
#include <string.h>
#include <error.h>
struct image {
    struct elfhdr eh;
    struct proghdr ph;
    uint32_t code[4];
};
static struct image img;
int main(void) {
    int rc, status = 0;
    // First verify malformed ELF leaves the old executable running.
    memset(&img, 0, sizeof(img));
    rc = exec("invalid", 7, (const unsigned char *)&img, sizeof(img));
    assert(rc == -E_INVAL_ELF);
    img.eh.e_magic = ELF_MAGIC;
    img.eh.e_elf[0] = 2; img.eh.e_elf[1] = 1;
    img.eh.e_type = 2; img.eh.e_machine = 243; img.eh.e_version = 1;
    img.eh.e_entry = 0x800000;
    img.eh.e_phoff = sizeof(struct elfhdr);
    img.eh.e_ehsize = sizeof(struct elfhdr);
    img.eh.e_phentsize = sizeof(struct proghdr); img.eh.e_phnum = 1;
    img.ph.p_type = ELF_PT_LOAD; img.ph.p_flags = ELF_PF_R | ELF_PF_X;
    img.ph.p_offset = sizeof(struct elfhdr) + sizeof(struct proghdr);
    img.ph.p_va = img.eh.e_entry;
    img.ph.p_filesz = img.ph.p_memsz = sizeof(img.code); img.ph.p_align = 1;
    // Tiny valid RV64 program: a0=SYS_exit, a1=42, ecall, loop.
    img.code[0] = 0x00100513; img.code[1] = 0x02a00593;
    img.code[2] = 0x00000073; img.code[3] = 0x0000006f;
    int pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        int ret = exec("new_image", 9, (const unsigned char *)&img, sizeof(img));
        panic("exec returned: %d", ret);
    }
    assert(waitpid(pid, &status) == 0 && status == 42);
    cprintf("exec image pass.\n");
    return 0;
}
