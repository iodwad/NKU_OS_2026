
obj/__user_hello.out:     file format elf64-littleriscv


Disassembly of section .text:

000000000080008a <sys_getpid>:
  80008a:	4549                	li	a0,18
  80008c:	4581                	li	a1,0
  80008e:	4601                	li	a2,0
  800090:	4681                	li	a3,0
  800092:	4701                	li	a4,0
  800094:	4781                	li	a5,0
  800096:	00000073          	ecall
  80009a:	2501                	sext.w	a0,a0
  80009c:	8082                	ret
