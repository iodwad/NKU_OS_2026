.text
.globl kernel_thread_entry
kernel_thread_entry:        # void kernel_thread_entry(void)
	/* 第一次 sret 到这里。此时 s0 保存 fn 的地址，s1 保存 arg。 */
	/* 将 arg 放入 a0，作为 C 函数的第一个参数。 */
	move a0, s1
	/* 调用 s0 指向的函数。比如 s0=init_main、s1=NULL 时执行 init_main(NULL)。 */
	jalr s0

	/* fn 返回后，a0 保存它的返回值。直接把这个值作为 do_exit() 的退出码。 */
	jal do_exit
