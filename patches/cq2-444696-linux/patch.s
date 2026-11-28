	.intel_syntax noprefix

	.section .flash_viewport,"ax"
	call	flash_viewport
	.fill	14, 1, 0x90

	.section .gfx_viewport_size,"ax"
	mov	ch, cl
	nop

	.section .sim_aspect,"ax"
	call	sim_aspect
	.fill	3, 1, 0x90

	.section .sim_aspect_inverse,"ax"
	call	sim_aspect
	.fill	3, 1, 0x90

	.section .mouse_x,"ax"
	call	mouse_x
	.fill	6, 1, 0x90

	.section .entity_x,"ax"
	call	stage_x_xmm0
	.fill	3, 1, 0x90

	.section .battle_x_a,"ax"
	call	stage_x_xmm1
	.fill	3, 1, 0x90

	.section .battle_x_b,"ax"
	call	stage_x_xmm0
	.fill	3, 1, 0x90

	.section .cave,"ax"
# give flash a centred 16:9 viewport on wider windows, then restore the original
flash_viewport:
	push	esi
	mov	esi, ecx
	push	dword ptr [esi+0x34]
	push	dword ptr [esi+0x3c]
	mov	ecx, [esi+0x2c]
	cmp	ecx, [esi+0x3c]
	jne	1f
	mov	eax, [esi+0x30]
	cmp	eax, [esi+0x40]
	jne	1f
	shl	eax, 4
	push	ecx
	xor	edx, edx
	mov	ecx, 9
	div	ecx
	pop	ecx
	cmp	eax, ecx
	jae	1f
	mov	[esi+0x3c], eax
	sub	ecx, eax
	shr	ecx, 1
	mov	[esi+0x34], ecx
	mov	edx, [ebp+0xc]
	call	battle_bars
1:
	lea	edx, [esi+0x2c]
	mov	eax, [esi]
	mov	ecx, [eax]
	sub	esp, 16
	mov	[esp+4], edx
	mov	[esp], eax
	call	dword ptr [ecx+0x54]
	add	esp, 16
	pop	dword ptr [esi+0x3c]
	pop	dword ptr [esi+0x34]
	pop	esi
	ret

# gameplay visibility uses the real aspect once it is wider than 16:9
sim_aspect:
	fild	dword ptr [esi+0x7c]
	fild	dword ptr [esi+0x78]
	fdiv	st, st(1)
	fstp	st(1)
	push	0x3fe38e39
	fld	dword ptr [esp]
	add	esp, 4
	fcomi	st, st(1)
	fcmovb	st, st(1)
	fstp	dword ptr [esp+0xc]
	fstp	st(0)
	ret

# window width in eax and height in edx
window_size:
	mov	ecx, ds:0x08c87300
	mov	eax, [ecx+0xe0]
	test	eax, eax
	jz	1f
	movzx	edx, word ptr [eax+0x26]
	movzx	eax, word ptr [eax+0x24]
	ret
1:
	mov	ecx, [ecx+4]
	mov	eax, [ecx+8]
	mov	edx, [ecx+0xc]
	ret

# flash takes mouse x relative to the viewport, so shift it into the centred frame
mouse_x:
	push	eax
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
	pop	eax
	mov	byte ptr [ebp-0x34], 0
	mov	dword ptr [ebp-0x38], 1
	ret

# screen x in 0..1 to stage units of the centred 16:9 frame
stage_x:
	push	eax
	push	edx
	push	ecx
	call	window_size
	lea	ecx, [eax+eax*8]
	shl	edx, 4
	push	0x44a00000
	push	0x3f000000
	cmp	ecx, edx
	jbe	1f
	push	edx
	push	ecx
	fsub	dword ptr [esp+8]
	fild	dword ptr [esp]
	fidiv	dword ptr [esp+4]
	fmulp	st(1), st
	fadd	dword ptr [esp+8]
	add	esp, 8
1:
	fmul	dword ptr [esp+4]
	add	esp, 8
	pop	ecx
	pop	edx
	pop	eax
	ret

stage_x_xmm0:
	sub	esp, 4
	movss	[esp], xmm0
	fld	dword ptr [esp]
	call	stage_x
	fstp	dword ptr [esp]
	movss	xmm0, [esp]
	add	esp, 4
	ret

stage_x_xmm1:
	sub	esp, 4
	movss	[esp], xmm1
	fld	dword ptr [esp]
	call	stage_x
	fstp	dword ptr [esp]
	movss	xmm1, [esp]
	add	esp, 4
	ret

# battles sit on a black matte at 16:9 so the bars go black while the border shows
battle_bars:
	test	byte ptr ds:0x08c7df18, 1
	jz	3f
	pushad
	mov	ebp, edx
	mov	edi, ecx
	sub	esp, 28
	mov	eax, ds:0x08c63398
	test	eax, eax
	jz	1f
	mov	[esp], eax
	call	0x081581c8
	test	al, al
	jz	1f
	test	byte ptr ds:0x08c58ac4, 1
	jz	2f
1:
	xor	ebx, ebx
	sub	esp, 12
	push	dword ptr [esi+0x30]
	push	dword ptr [esi+0x2c]
	push	ebx
	push	ebx
	push	ebp
	call	0x084fadb0
	add	esp, 32
	sub	esp, 12
	push	dword ptr [esi+0x30]
	push	edi
	push	ebx
	push	ebx
	push	ebp
	call	0x084fae44
	add	esp, 32
	call	clear_black
	mov	eax, [esi+0x2c]
	sub	eax, edi
	sub	esp, 12
	push	dword ptr [esi+0x30]
	push	edi
	push	ebx
	push	eax
	push	ebp
	call	0x084fae44
	add	esp, 32
	call	clear_black
	sub	esp, 12
	push	dword ptr [esi+0x30]
	push	dword ptr [esi+0x2c]
	push	ebx
	push	ebx
	push	ebp
	call	0x084fae44
	add	esp, 32
2:
	add	esp, 28
	popad
3:
	ret

clear_black:
	sub	esp, 28
	mov	[esp], ebp
	mov	dword ptr [esp+4], offset black
	mov	dword ptr [esp+8], 1
	mov	dword ptr [esp+12], 0
	mov	dword ptr [esp+16], 0
	call	0x084fa00a
	add	esp, 28
	ret

	.balign	4
black:
	.long	0, 0, 0, 0x3f800000
