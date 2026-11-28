	.intel_syntax noprefix

	.section .flash_viewport,"ax"
	call	flash_viewport
	.fill	15, 1, 0x90

	.section .gfx_viewport_size,"ax"
	jmp	0x08545550
	nop

	.section .sim_aspect,"ax"
	call	sim_aspect
	.fill	3, 1, 0x90

	.section .sim_aspect_inv,"ax"
	call	sim_aspect
	.fill	3, 1, 0x90

	.section .mouse_x,"ax"
	call	mouse_x
	nop
	nop

	.section .battle_x_a,"ax"
	fld	dword ptr [esp+0xc8]
	call	stage_x
	nop

	.section .battle_x_b,"ax"
	fld	dword ptr [esp+0xec]
	call	stage_x
	nop

	.section .entity_x,"ax"
	call	stage_x
	nop

	.section .mode_match,"ax"
	jmp	mode_match
	.fill	7, 1, 0x90

# library search path becomes runpath so the runtime's own sdl2 is preferred
	.section .library_path,"a"
	.long	0x1d

	.section .cave,"ax"
# give flash a centred 16:9 viewport on wider windows, then restore the original
flash_viewport:
	push	esi
	mov	esi, [ebx+0x44]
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
	mov	edx, [esp+0x64]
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
	fld	dword ptr ds:0x08ee9b24
	fcomi	st, st(1)
	fcmovb	st, st(1)
	fstp	dword ptr [esp+0xc]
	fstp	st(0)
	ret

	.section .cave_b,"ax"
# screen x in 0..1 to stage units of the centred 16:9 frame
stage_x:
	push	eax
	push	edx
	mov	eax, ds:0x09192980
	mov	eax, [eax+0xcc]
	test	eax, eax
	jz	1f
	movzx	edx, word ptr [eax+0x20]
	movzx	eax, word ptr [eax+0x22]
	lea	edx, [edx+edx*8]
	shl	eax, 4
	cmp	edx, eax
	jbe	1f
	push	eax
	push	edx
	fsub	dword ptr ds:0x08eca008
	fild	dword ptr [esp]
	fidiv	dword ptr [esp+4]
	fmulp	st(1), st
	fadd	dword ptr ds:0x08eca008
	add	esp, 8
1:
	fmul	dword ptr ds:0x08f2a8c0
	pop	edx
	pop	eax
	ret

# flash takes mouse x relative to the viewport, so shift it into the centred frame
mouse_x:
	mov	[esp+4], ebx
	push	eax
	push	ecx
	mov	eax, ds:0x09192980
	mov	eax, [eax+0xcc]
	xor	ecx, ecx
	test	eax, eax
	jz	2f
	movzx	ecx, word ptr [eax+0x20]
	movzx	eax, word ptr [eax+0x22]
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
2:
	mov	edx, [esp+0x20]
	sub	edx, ecx
	pop	ecx
	pop	eax
	ret

# battles sit on a black matte at 16:9, so the side bars go black too
battle_bars:
	cmp	byte ptr ds:0x091a5710, 0
	je	3f
	pushad
	mov	ebp, edx
	mov	edi, ecx
	sub	esp, 28
	mov	eax, ds:0x091863c0
	test	eax, eax
	jz	1f
	mov	[esp], eax
	call	0x08662730
	test	al, al
	jnz	2f
1:
	xor	ebx, ebx
	sub	esp, 12
	push	dword ptr [esi+0x30]
	push	dword ptr [esi+0x2c]
	push	ebx
	push	ebx
	push	ebp
	call	0x08926c90
	add	esp, 32
	sub	esp, 12
	push	dword ptr [esi+0x30]
	push	edi
	push	ebx
	push	ebx
	push	ebp
	call	0x08926d20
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
	call	0x08926d20
	add	esp, 32
	call	clear_black
	sub	esp, 12
	push	dword ptr [esi+0x30]
	push	dword ptr [esi+0x2c]
	push	ebx
	push	ebx
	push	ebp
	call	0x08926d20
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
	call	0x08926020
	add	esp, 28
	ret

	.balign	4
black:
	.long	0, 0, 0, 0x3f800000

# keep the exact match, then accept the saved size with a refresh one hz off
mode_match:
	cmp	ebx, edx
	jb	0x08a816e0
	fstp	st(0)
	mov	eax, [esp+0x28]
	xor	ebx, ebx
1:
	fild	dword ptr [eax+0xc]
	fld	dword ptr [ecx+0x64]
	fucomip	st, st(1)
	fstp	st(0)
	jp	2f
	jne	2f
	fild	dword ptr [eax+0x10]
	fld	dword ptr [ecx+0x68]
	fucomip	st, st(1)
	fstp	st(0)
	jp	2f
	jne	2f
	fild	dword ptr [eax+0x14]
	fsub	dword ptr [ecx+0x70]
	fabs
	fld1
	fucomip	st, st(1)
	fstp	st(0)
	jae	0x08a81730
2:
	add	ebx, 1
	add	eax, 0x18
	cmp	ebx, edx
	jb	1b
	jmp	0x08a818f8
