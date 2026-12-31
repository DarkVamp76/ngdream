/* void flat_thunk(struct frame *f): switches to the flat segments and stack, jumps (far) to the stub (call *%eax; ljmp *retfar), which comes back to _flat_thunk_back; switches back.
   frame: 0 new esp (4) + 4 flat ss (2); 8 stub offset (4) + 12 flat cs (2); 16 function (4); 20 old esp (4) + 24 old ss (2); 28 result (4); 36 linear address of frame+8 */
	.text
	.globl	_flat_thunk
_flat_thunk:
	pushal
	pushl	%ds
	pushl	%es
	pushl	%fs
	pushl	%gs
	movl	52(%esp), %esi
	movl	%esp, 20(%esi)
	movw	%ss, 24(%esi)
	movl	16(%esi), %eax
	movl	36(%esi), %edi
	movw	4(%esi), %dx
	movw	%dx, %es
	movw	%dx, %fs
	movw	%dx, %gs
	lss	0(%esi), %esp
	movw	%dx, %ds
	ljmp	*(%edi)
	.globl	_flat_thunk_back
_flat_thunk_back:
	popl	%ebx
	movl	%eax, 28(%ebx)
	lss	20(%ebx), %esp
	popl	%gs
	popl	%fs
	popl	%es
	popl	%ds
	popal
	ret
