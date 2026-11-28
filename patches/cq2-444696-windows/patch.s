	.intel_syntax noprefix

	.section .flash,"ax"
	call	flash_viewport
	.fill	11, 1, 0x90

	.section .size_rule,"ax"
	xchg	ax, ax

	.section .sim,"ax"
	call	sim_aspect
	nop

	.section .sim_inv,"ax"
	call	sim_aspect
	nop

	.section .mouse,"ax"
	call	mouse_x

	.section .entity,"ax"
	call	stage_x
	nop

	.section .battle_a,"ax"
	call	stage_x
	nop

	.section .battle_b,"ax"
	call	stage_x
	nop

# the caves use fixed addresses, so the image keeps its preferred base
	.section .dll_flags,"a"
	.short	0x8100

	.section .cave,"ax"
# give flash a centred 16:9 viewport on wider windows, then restore the original
flash_viewport:
	push	ebx
	mov	ebx, [esi+0x50]
	push	dword ptr [ebx+0x34]
	push	dword ptr [ebx+0x3c]
	mov	ecx, [ebx+0x2c]
	cmp	ecx, [ebx+0x3c]
	jne	1f
	mov	eax, [ebx+0x30]
	cmp	eax, [ebx+0x40]
	jne	1f
	shl	eax, 4
	push	ecx
	xor	edx, edx
	mov	ecx, 9
	div	ecx
	pop	ecx
	cmp	eax, ecx
	jae	1f
	mov	[ebx+0x3c], eax
	sub	ecx, eax
	shr	ecx, 1
	mov	[ebx+0x34], ecx
1:
	lea	eax, [ebx+0x2c]
	mov	ecx, [ebx]
	push	eax
	mov	edx, [ecx]
	call	dword ptr [edx+0x50]
	pop	dword ptr [ebx+0x3c]
	pop	dword ptr [ebx+0x34]
	pop	ebx
	ret

# gameplay visibility uses the real aspect once it is wider than 16:9
sim_aspect:
	fild	dword ptr [ebx+0x98]
	fild	dword ptr [ebx+0x94]
	fdiv	st, st(1)
	fstp	st(1)
	fld	dword ptr ds:0x00c10b8c
	fcomi	st, st(1)
	fcmovb	st, st(1)
	fstp	st(1)
	ret

# window width in eax and height in edx, from the game's own getters
window_size:
	push	ecx
	push	dword ptr ds:0x00c8a744
	call	0x0082b6e0
	push	eax
	push	dword ptr ds:0x00c8a744
	call	0x0082b680
	pop	edx
	pop	ecx
	ret

# flash takes mouse x relative to the viewport, so shift it into the centred frame
mouse_x:
	push	ecx
	push	edx
	call	window_size
	mov	ecx, eax
	mov	eax, edx
	shl	eax, 4
	push	ecx
	xor	edx, edx
	mov	ecx, 9
	div	ecx
	pop	ecx
	sub	ecx, eax
	ja	1f
	xor	ecx, ecx
1:
	shr	ecx, 1
	sub	ebx, ecx
	pop	edx
	pop	ecx
	mov	eax, [ebp-8]
	fldz
	ret

# screen x in 0..1 to stage units of the centred 16:9 frame
stage_x:
	sub	esp, 4
	fstp	dword ptr [esp]
	push	eax
	push	edx
	push	ecx
	call	window_size
	fld	dword ptr [esp+12]
	lea	ecx, [eax+eax*8]
	shl	edx, 4
	cmp	ecx, edx
	jbe	1f
	push	edx
	push	ecx
	fsub	qword ptr ds:0x00bbf830
	fild	dword ptr [esp]
	fidiv	dword ptr [esp+4]
	fmulp	st(1), st
	fadd	qword ptr ds:0x00bbf830
	add	esp, 8
1:
	fmul	qword ptr ds:0x00bc0278
	pop	ecx
	pop	edx
	pop	eax
	add	esp, 4
	ret
