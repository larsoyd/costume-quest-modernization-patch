	.intel_syntax noprefix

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

	# warmup keeps its own time up to 90 s
	.section .warm_clamp_p,"ax"
	# jb 0x004fe2c9
	.byte	0x72, 0x03

	.section .warm_clamp_r,"ax"
	# jb 0x004fe429
	.byte	0x72, 0x03

	.section .cqmod,"ax"
# eax gets the centred 16:9 frame left offset, edx its width, zf when none
frame_left:
	mov	eax, ds:gfx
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
	cmp	byte ptr ds:battle_world, 0
	je	3f
	pushad
	mov	eax, ds:cutscenes
	test	eax, eax
	jz	1f
	call	is_cutscene_playing
	test	al, al
	jnz	2f
1:
	mov	eax, ds:gfx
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
	mov	eax, [edi+0x3c]
	cmp	eax, [esp]
	je	2f
	call	menu_bars
2:
	pop	dword ptr [edi+0x3c]
	pop	dword ptr [edi+0x34]
	pop	edi
	ret

# gameplay visibility uses the real aspect once it is wider than 16:9
sim_aspect:
	fild	dword ptr [ebx+0x88]
	fild	dword ptr [ebx+0x84]
	fdiv	st, st(1)
	fstp	st(1)
	fld	dword ptr ds:aspect_16_9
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
	mov	ecx, ds:flash_manager
	ret

# screen x in 0..1 to stage units of the centred 16:9 frame
stage_x:
	sub	esp, 12
	mov	[esp], eax
	mov	[esp+4], edx
	mov	eax, ds:gfx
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

stage_x_scale:
	mov	[esp+8], edx
	fild	dword ptr [esp+8]
	mov	[esp+8], eax
	fidiv	dword ptr [esp+8]
	movss	[esp+8], xmm0
	fld	dword ptr [esp+8]
	fsub	dword ptr ds:half
	fmulp	st(1), st
	fadd	dword ptr ds:half
	fstp	dword ptr [esp+8]
	movss	xmm0, [esp+8]
stage_x_done:
	mulss	xmm0, dword ptr ds:stage_width
	mov	eax, [esp]
	mov	edx, [esp+4]
	add	esp, 12
	ret

# the side bars take the backdrop of the in-game menu being drawn
# and stay black while no game runs, as nothing else draws there
menu_bars:
	pushad
	mov	eax, ds:sessions
	test	eax, eax
	jz	5f
	call	active_session
	test	eax, eax
	jz	5f
	mov	eax, [eax+0x14]
	test	eax, eax
	jz	5f
	mov	esi, [esp+4]
	xor	ebx, ebx
1:
	cmp	esi, [eax+ebx*4+0x14c]
	je	6f
	inc	ebx
	cmp	ebx, 6
	jb	1b
	cmp	dword ptr [eax+0xdc], 0
	je	9f
	call	local_player_hud
	test	eax, eax
	jz	9f
	cmp	byte ptr [eax+0xdc], 0
	je	9f
	mov	esi, [esp+4]
	cmp	esi, [eax+0xd8]
	jne	9f
	mov	ebx, 6
	jmp	6f
5:
	mov	ebx, 4
6:
	mov	ebx, [menu_dim+ebx*4]
	test	ebx, ebx
	jz	9f
	mov	eax, ds:gfx
	mov	eax, [eax+8]
	mov	ebp, [eax+0xa4]
	test	ebp, ebp
	jz	9f
	mov	edi, [esp]
	call	bar_quads
9:
	popad
	ret

# backdrop per gui slot from stamp shop to sell screen, then the costume chooser
# the two pause screens draw none of their own
menu_dim:
	.long	0xb9000000, 0xb9000000, 0, 0, 0xff000000, 0xff666666, 0xbd000000

# blend both bars in colour ebx and put every device state back after
bar_quads:
	sub	esp, 272
	lea	eax, [esp+268]
	push	eax
	push	1
	push	ebp
	mov	eax, [ebp]
	call	dword ptr [eax+0xec]
	test	eax, eax
	jnz	8f
	xor	eax, eax
	mov	[esp+240], eax
	mov	[esp+244], eax
	mov	[esp+256], eax
	mov	dword ptr [esp+260], 0x3f800000
	mov	eax, [edi+0x2c]
	mov	[esp+248], eax
	mov	eax, [edi+0x30]
	mov	[esp+252], eax
	lea	eax, [esp+240]
	push	eax
	push	ebp
	mov	eax, [ebp]
	call	dword ptr [eax+0xbc]
	mov	esi, offset bar_states
1:
	push	dword ptr [esi+4]
	push	dword ptr [esi]
	push	ebp
	mov	eax, [ebp]
	call	dword ptr [eax+0xe4]
	add	esi, 8
	cmp	esi, offset bar_stages
	jb	1b
2:
	push	dword ptr [esi+8]
	push	dword ptr [esi+4]
	push	dword ptr [esi]
	push	ebp
	mov	eax, [ebp]
	call	dword ptr [eax+0x10c]
	add	esi, 12
	cmp	esi, offset bar_corners
	jb	2b
	push	0
	push	0
	push	ebp
	mov	eax, [ebp]
	call	dword ptr [eax+0x104]
	push	0
	push	ebp
	mov	eax, [ebp]
	call	dword ptr [eax+0x170]
	push	0
	push	ebp
	mov	eax, [ebp]
	call	dword ptr [eax+0x1ac]
	push	0x44
	push	ebp
	mov	eax, [ebp]
	call	dword ptr [eax+0x164]
	mov	edx, esp
	push	dword ptr [edi+0x30]
	push	dword ptr [edi+0x34]
	push	0
	call	bar_tris
	mov	eax, [edi+0x2c]
	push	dword ptr [edi+0x30]
	push	eax
	sub	eax, [edi+0x34]
	push	eax
	call	bar_tris
	mov	eax, esp
	push	20
	push	eax
	push	4
	push	4
	push	ebp
	mov	eax, [ebp]
	call	dword ptr [eax+0x14c]
	mov	eax, [esp+268]
	push	eax
	mov	eax, [eax]
	call	dword ptr [eax+0x14]
	mov	eax, [esp+268]
	push	eax
	mov	eax, [eax]
	call	dword ptr [eax+8]
8:
	add	esp, 272
	ret

# six vertices at edx for x0 to x1 over the full height, args x0 x1 height
bar_tris:
	push	esi
	xor	esi, esi
1:
	movzx	ecx, byte ptr [bar_corners+esi]
	mov	eax, ecx
	and	eax, 1
	mov	eax, [esp+8+eax*4]
	shr	ecx, 1
	neg	ecx
	and	ecx, [esp+16]
	push	eax
	fild	dword ptr [esp]
	fsub	dword ptr ds:half
	fstp	dword ptr [edx]
	mov	[esp], ecx
	fild	dword ptr [esp]
	fsub	dword ptr ds:half
	fstp	dword ptr [edx+4]
	pop	eax
	mov	dword ptr [edx+8], 0
	mov	dword ptr [edx+12], 0x3f800000
	mov	[edx+16], ebx
	add	edx, 20
	inc	esi
	cmp	esi, 6
	jb	1b
	pop	esi
	ret	12

# no depth, stencil, scissor or culling, source alpha over the scene
bar_states:
	.long	7, 0, 14, 0, 15, 0, 19, 5, 20, 6, 22, 1, 27, 1, 28, 0, 52, 0, 137, 0
	.long	168, 0xf, 171, 1, 174, 0, 194, 0, 206, 0
# stage 0 passes the vertex colour, stage 1 is off
bar_stages:
	.long	0, 1, 2, 0, 2, 0, 0, 4, 2, 0, 5, 0, 1, 1, 1, 1, 4, 1
bar_corners:
	.byte	0, 1, 2, 1, 3, 2
