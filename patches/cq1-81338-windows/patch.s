	.intel_syntax noprefix

# loaded at its preferred base, so the new code's absolute addresses hold
	.section .image_flags,"a"
	.short	0x8100

# the zero padding after the code section is loaded and holds new code
	.section .code_size,"a"
	.long	0x547e00

	.section .flash_viewport,"ax"
	call	flash_viewport
	.fill	11, 1, 0x90

	.section .sim_aspect,"ax"
	call	sim_aspect
	nop

	.section .sim_aspect_inv,"ax"
	call	sim_aspect
	nop

	.section .mouse_x,"ax"
	call	mouse_x
	nop

	.section .battle_x_a,"ax"
	call	stage_x
	.fill	3, 1, 0x90

	.section .battle_x_b,"ax"
	call	stage_x
	.fill	3, 1, 0x90

	.section .entity_x,"ax"
	call	stage_x
	.fill	3, 1, 0x90

	.section .cave,"ax"
# eax gets the centred 16:9 frame left offset, edx its width, zf when none
frame_left:
	mov	eax, ds:0xa8fc84
	mov	eax, [eax+0xdc]
	test	eax, eax
	jz	2f
	push	ecx
	movzx	ecx, word ptr [eax+0x20]
	movzx	eax, word ptr [eax+0x22]
	shl	eax, 4
	mov	edx, 0x38e38e39
	mul	edx
	shr	edx, 1
	mov	eax, ecx
	pop	ecx
	sub	eax, edx
	ja	1f
	xor	eax, eax
1:
	shr	eax, 1
2:
	test	eax, eax
	ret

# battles sit on a black matte at 16:9, so the side bars go black too
battle_bars:
	cmp	byte ptr ds:0xa8f879, 0
	je	3f
	pushad
	mov	eax, ds:0xa8fd08
	test	eax, eax
	jz	1f
	call	0x005ae400
	test	al, al
	jnz	2f
1:
	mov	eax, ds:0xa8fc84
	mov	eax, [eax+8]
	mov	ebx, [eax+0xa4]
	test	ebx, ebx
	jz	2f
	mov	eax, [edi+0x2c]
	mov	edx, [edi+0x30]
	mov	ecx, [edi+0x34]
	push	edx
	push	eax
	push	0
	sub	eax, ecx
	push	eax
	push	edx
	push	ecx
	push	0
	push	0
	push	0x3f800000
	push	0
	push	edx
	push	dword ptr [edi+0x2c]
	push	0
	push	0
	mov	eax, esp
	push	eax
	push	ebx
	mov	eax, [ebx]
	call	dword ptr [eax+0xbc]
	push	0
	push	0xae
	push	ebx
	mov	eax, [ebx]
	call	dword ptr [eax+0xe4]
	add	esp, 24
	mov	eax, esp
	push	0
	push	0x3f800000
	push	0xff000000
	push	1
	push	eax
	push	2
	push	ebx
	mov	eax, [ebx]
	call	dword ptr [eax+0xac]
	add	esp, 32
2:
	popad
3:
	ret

	.section .cave_e,"ax"
# give flash a centred 16:9 viewport on wider windows, then restore the original
flash_viewport:
	push	edi
	mov	edi, [esi+0x44]
	push	dword ptr [edi+0x34]
	push	dword ptr [edi+0x3c]
	mov	eax, [edi+0x2c]
	cmp	eax, [edi+0x3c]
	jne	1f
	call	frame_left
	jz	1f
	mov	[edi+0x34], eax
	mov	[edi+0x3c], edx
	call	battle_bars
1:
	lea	eax, [edi+0x2c]
	mov	ecx, [edi]
	mov	edx, [ecx]
	push	eax
	call	dword ptr [edx+0x50]
	pop	dword ptr [edi+0x3c]
	pop	dword ptr [edi+0x34]
	pop	edi
	ret

	.section .cave_c,"ax"
# gameplay visibility uses the real aspect once it is wider than 16:9
sim_aspect:
	fild	dword ptr [ebx+0x88]
	fild	dword ptr [ebx+0x84]
	fdiv	st, st(1)
	fstp	st(1)
	fld	dword ptr ds:0xa2f778
	fcomi	st, st(1)
	fcmovb	st, st(1)
	fstp	st(1)
	ret

# flash takes mouse x relative to the viewport, so shift it into the centred frame
mouse_x:
	push	eax
	push	edx
	call	frame_left
	sub	esi, eax
	pop	edx
	pop	eax
	mov	ecx, ds:0xa8fd64
	ret

	.section .cave_d,"ax"
# screen x in 0..1 to stage units of the centred 16:9 frame
stage_x:
	sub	esp, 12
	mov	[esp], eax
	mov	[esp+4], edx
	mov	eax, ds:0xa8fc84
	mov	eax, [eax+0xdc]
	test	eax, eax
	jz	1f
	movzx	edx, word ptr [eax+0x20]
	movzx	eax, word ptr [eax+0x22]
	shl	eax, 4
	lea	edx, [edx+edx*8]
	cmp	edx, eax
	jbe	1f
	jmp	stage_x_scale
1:
	jmp	stage_x_done

	.section .cave_b,"ax"
stage_x_scale:
	mov	[esp+8], edx
	fild	dword ptr [esp+8]
	mov	[esp+8], eax
	fidiv	dword ptr [esp+8]
	movss	[esp+8], xmm0
	fld	dword ptr [esp+8]
	fsub	dword ptr ds:0x009595c0
	fmulp	st(1), st
	fadd	dword ptr ds:0x009595c0
	fstp	dword ptr [esp+8]
	movss	xmm0, [esp+8]
stage_x_done:
	mulss	xmm0, dword ptr ds:0x0096e11c
	mov	eax, [esp]
	mov	edx, [esp+4]
	add	esp, 12
	ret
