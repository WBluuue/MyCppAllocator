# Representative GCC 16.2.1 Release scalar functions, original run.
arithmetic_pure:
.LFB9338:
	.cfi_startproc
	shrq	$3, %rdi
	leaq	-1(%rdi), %rax
	ret
	.cfi_endproc
.LFE9338:
	.size	arithmetic_pure, .-arithmetic_pure

arithmetic_full:
.LFB9339:
	.cfi_startproc
	cmpq	$512, %rdi
	ja	.L298
	cmpq	$64, %rsi
	ja	.L298
	movl	$8, %eax
	cmpq	%rax, %rsi
	cmovb	%rax, %rsi
	testq	%rdi, %rdi
	movl	$1, %eax
	cmove	%rax, %rdi
	leaq	-1(%rsi,%rdi), %rax
	negq	%rsi
	andq	%rsi, %rax
	shrq	$3, %rax
	subq	$1, %rax
	ret
	.p2align 4,,10
	.p2align 3
.L298:
	movl	$64, %eax
	ret
	.cfi_endproc
.LFE9339:
	.size	arithmetic_full, .-arithmetic_full

piecewise_pure:
.LFB9365:
	.cfi_startproc
	cmpq	$64, %rdi
	jbe	.L325
	cmpq	$128, %rdi
	jbe	.L326
	leaq	-129(%rdi), %rdx
	leaq	-257(%rdi), %rax
	shrq	$5, %rdx
	shrq	$6, %rax
	addq	$12, %rdx
	addq	$16, %rax
	cmpq	$256, %rdi
	cmovbe	%rdx, %rax
	ret
	.p2align 4,,10
	.p2align 3
.L326:
	subq	$65, %rdi
	shrq	$4, %rdi
	leaq	8(%rdi), %rax
	ret
	.p2align 4,,10
	.p2align 3
.L325:
	leaq	-1(%rdi), %rax
	shrq	$3, %rax
	ret
	.cfi_endproc
.LFE9365:
	.size	piecewise_pure, .-piecewise_pure

piecewise_full:
.LFB9366:
	.cfi_startproc
	cmpq	$512, %rdi
	ja	.L332
	cmpq	$64, %rsi
	ja	.L332
	movl	$8, %eax
	cmpq	%rax, %rsi
	cmovb	%rax, %rsi
	testq	%rdi, %rdi
	movl	$1, %eax
	cmove	%rax, %rdi
	leaq	-1(%rsi,%rdi), %rdx
	negq	%rsi
	andq	%rsi, %rdx
	cmpq	$64, %rdx
	jbe	.L333
	cmpq	$128, %rdx
	jbe	.L334
	leaq	-129(%rdx), %rcx
	leaq	-257(%rdx), %rax
	shrq	$5, %rcx
	shrq	$6, %rax
	addq	$12, %rcx
	addq	$16, %rax
	cmpq	$256, %rdx
	cmovbe	%rcx, %rax
	ret
	.p2align 4,,10
	.p2align 3
.L332:
	movl	$20, %eax
	ret
	.p2align 4,,10
	.p2align 3
.L333:
	leaq	-1(%rdx), %rax
	shrq	$3, %rax
	ret
	.p2align 4,,10
	.p2align 3
.L334:
	subq	$65, %rdx
	shrq	$4, %rdx
	leaq	8(%rdx), %rax
	ret
	.cfi_endproc
.LFE9366:
	.size	piecewise_full, .-piecewise_full

bitwise_pure:
.LFB9367:
	.cfi_startproc
	shrq	$3, %rdi
	movl	$63, %edx
	leaq	-1(%rdi), %rax
	bsrq	%rax, %rcx
	movq	%rax, %rsi
	xorq	$63, %rcx
	subq	%rcx, %rdx
	leal	-2(%rdx), %ecx
	shrq	%cl, %rsi
	leal	0(,%rcx,4), %edx
	addq	%rsi, %rdx
	cmpq	$8, %rax
	cmovnb	%rdx, %rax
	ret
	.cfi_endproc
.LFE9367:
	.size	bitwise_pure, .-bitwise_pure

bitwise_full:
.LFB9368:
	.cfi_startproc
	cmpq	$512, %rdi
	ja	.L339
	cmpq	$64, %rsi
	ja	.L339
	movl	$8, %eax
	movl	$63, %edx
	cmpq	%rax, %rsi
	cmovb	%rax, %rsi
	testq	%rdi, %rdi
	movl	$1, %eax
	cmove	%rax, %rdi
	leaq	-1(%rsi,%rdi), %rax
	negq	%rsi
	andq	%rsi, %rax
	shrq	$3, %rax
	subq	$1, %rax
	bsrq	%rax, %rcx
	movq	%rax, %rdi
	xorq	$63, %rcx
	subq	%rcx, %rdx
	leal	-2(%rdx), %ecx
	shrq	%cl, %rdi
	leal	0(,%rcx,4), %edx
	addq	%rdi, %rdx
	cmpq	$8, %rax
	cmovnb	%rdx, %rax
	ret
	.p2align 4,,10
	.p2align 3
.L339:
	movl	$20, %eax
	ret
	.cfi_endproc
.LFE9368:
	.size	bitwise_full, .-bitwise_full

lut_pure:
.LFB9369:
	.cfi_startproc
	shrq	$3, %rdi
	leaq	_ZN14mycppallocator6detail11index_tableE(%rip), %rax
	movzbl	-1(%rax,%rdi), %eax
	ret
	.cfi_endproc
.LFE9369:
	.size	lut_pure, .-lut_pure

lut_full:
.LFB9370:
	.cfi_startproc
	cmpq	$64, %rsi
	ja	.L343
	cmpq	$512, %rdi
	ja	.L343
	movl	$8, %eax
	leaq	_ZN14mycppallocator6detail11index_tableE(%rip), %rdx
	cmpq	%rax, %rsi
	cmovb	%rax, %rsi
	testq	%rdi, %rdi
	movl	$1, %eax
	cmove	%rax, %rdi
	leaq	-1(%rsi,%rdi), %rax
	negq	%rsi
	andq	%rsi, %rax
	shrq	$3, %rax
	movzbl	-1(%rdx,%rax), %eax
	ret
	.p2align 4,,10
	.p2align 3
.L343:
	movl	$20, %eax
	ret
	.cfi_endproc
.LFE9370:
	.size	lut_full, .-lut_full
