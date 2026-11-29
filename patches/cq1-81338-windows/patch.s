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

	.section .rate_scale,"ax"
	call	apply_rate
	ret
	.fill	130, 1, 0xcc

	.section .rate_check,"ax"
	call	rate_check
	.fill	3, 1, 0x90

	.section .bullet_step,"ax"
	call	rate_dt
	nop

	.section .flash_timer,"ax"
	call	flash_timer
	.fill	3, 1, 0x90

	.section .flash_pad,"ax"
	call	rate_dt
	nop

	.section .flash_movie,"ax"
	call	rate_dt
	nop

	.section .path_tick4,"ax"
	call	path_tick4
	nop
	nop

	.section .path_tick14,"ax"
	call	path_tick14
	nop
	nop

	.section .conav_tick30,"ax"
	call	conav_tick30
	nop

	.section .fall_tick2_a,"ax"
	call	fall_tick2
	nop
	nop

	.section .fall_tick2_b,"ax"
	call	fall_tick2
	nop
	nop

	.section .loco_ticks,"ax"
	call	loco_ticks
	nop

	.section .step_min,"ax"
	call	min_step_sq
	.fill	3, 1, 0x90

	.section .step_retry,"ax"
	call	stair_step

	.section .trigger_tick,"ax"
	call	trigger_due
	# jnz 0x0060fe41
	.byte	0x75, 0x0b
	nop
	nop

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

# refresh rate of the current display mode, 30 to 240, else 30
cur_rate:
	mov	eax, ds:gfx
	test	eax, eax
	jz	9f
	mov	eax, [eax+8]
	test	eax, eax
	jz	9f
	mov	ecx, [eax+0x170]
	cmp	ecx, [eax+0x164]
	jae	9f
	mov	edx, [eax+0x168]
	imul	ecx, ecx, 0x1c
	mov	eax, [edx+ecx+0x18]
	cmp	eax, 30
	jl	9f
	cmp	eax, 240
	jle	8f
	mov	eax, 240
8:
	ret
9:
	mov	eax, 30
	ret

# world in eax steps at the display rate, the 30 Hz constants stay at 30 Hz
apply_rate:
	push	ebx
	mov	ebx, eax
	call	cur_rate
	cvtsi2ss	xmm1, eax
	movss	xmm0, dword ptr ds:one
	divss	xmm0, xmm1
	movss	xmm2, [ebx+0xa50]
	mulss	xmm0, xmm2
	movss	[ebx+0xa40], xmm0
	divss	xmm1, xmm2
	movss	[ebx+0xa44], xmm1
	movss	xmm0, [ebx+0xa54]
	mov	ecx, 2
	comiss	xmm0, dword ptr ds:above_one
	jbe	1f
	mov	ecx, 8
1:
	mulss	xmm0, xmm2
	movss	[ebx+0xa48], xmm0
	mov	byte ptr [ebx+0xa58], 0
	xor	edx, edx
	push	ecx
	mov	ecx, 30
	div	ecx
	pop	ecx
	imul	ecx, eax
	mov	[ebx+0xa38], ecx
	pop	ebx
	ret

# flag a rate change so the world in ecx picks up the new display mode
rate_check:
	push	ecx
	call	cur_rate
	pop	ecx
	push	eax
	fild	dword ptr [esp]
	pop	eax
	fdiv	dword ptr [ecx+0xa50]
	fsub	dword ptr [ecx+0xa44]
	fabs
	fld	dword ptr ds:half
	fcomip	st, st(1)
	fstp	st(0)
	ja	1f
	mov	byte ptr [ecx+0xa58], 1
1:
	movss	xmm0, [ecx+0xa40]
	ret

# st0 gets one display frame in seconds, every register and flag kept
rate_dt:
	pushfd
	push	eax
	push	ecx
	push	edx
	call	cur_rate
	cmp	eax, 30
	jne	1f
	fld	dword ptr ds:one_30
	jmp	2f
1:
	push	eax
	fld1
	fidiv	dword ptr [esp]
	pop	eax
2:
	pop	edx
	pop	ecx
	pop	eax
	popfd
	ret

flash_timer:
	sub	esp, 4
	call	rate_dt
	fstp	dword ptr [esp]
	addss	xmm0, [esp]
	add	esp, 4
	ret

# steps under 2.5 mm per 30 Hz tick are dropped, keep that speed at any rate
min_step_sq:
	pushfd
	push	eax
	push	ecx
	push	edx
	sub	esp, 4
	call	cur_rate
	movss	xmm0, dword ptr ds:min_step_30
	cmp	eax, 30
	je	1f
	call	rate_dt
	fmul	st, st(0)
	fmul	dword ptr ds:min_step_k
	fstp	dword ptr [esp]
	movss	xmm0, [esp]
1:
	add	esp, 4
	pop	edx
	pop	ecx
	pop	eax
	popfd
	ret

loco_ticks:
	push	eax
	push	ecx
	push	edx
	call	cur_rate
	fld	dword ptr ds:eight
	cmp	eax, 30
	je	1f
	push	eax
	fimul	dword ptr [esp]
	fdiv	dword ptr ds:thirty
	pop	eax
1:
	pop	edx
	pop	ecx
	pop	eax
	ret

# ecx becomes ecx * rate / 30, so tick timeouts keep their wall-clock length
scale_ecx:
	push	eax
	push	edx
	push	ecx
	call	cur_rate
	pop	ecx
	imul	eax, ecx
	xor	edx, edx
	mov	ecx, 30
	div	ecx
	mov	ecx, eax
	pop	edx
	pop	eax
	ret

# the original tests count >= n + 1, so compare with the scaled n + 1
path_tick4:
	push	ecx
	mov	ecx, 4
	call	scale_ecx
	inc	ecx
	inc	dword ptr [edi+0x74]
	cmp	[edi+0x74], ecx
	pop	ecx
	ret

path_tick14:
	push	ecx
	mov	ecx, 14
	call	scale_ecx
	inc	ecx
	inc	dword ptr [edi+0x78]
	cmp	[edi+0x78], ecx
	pop	ecx
	ret

fall_tick2:
	push	ecx
	mov	ecx, 2
	call	scale_ecx
	inc	ecx
	add	[edi+0x14], esi
	cmp	[edi+0x14], ecx
	pop	ecx
	ret

conav_tick30:
	push	eax
	push	ecx
	push	edx
	call	cur_rate
	mov	ecx, [esp+8]
	mov	[ecx], eax
	pop	edx
	pop	ecx
	pop	eax
	ret

# player trigger volumes sample overlaps at 30 Hz like the original game
trigger_due:
	push	eax
	push	ecx
	push	edx
	cmp	dword ptr [edx+0xa2c], 1
	jbe	1f
	call	cur_rate
	xor	edx, edx
	mov	ecx, 30
	div	ecx
	mov	ecx, eax
	mov	eax, [esp]
	mov	eax, [eax+0xa2c]
	xor	edx, edx
	div	ecx
	test	edx, edx
	jmp	2f
1:
	or	ecx, 1
2:
	pop	edx
	pop	ecx
	pop	eax
	ret

# smooth per-frame stair climb when a short step is pushed back by a step bevel
	.set	F, 0x190
	.set	DT, F+24
stair_step:
	fld	dword ptr ds:one_30
	fdiv	dword ptr [esp+4]
	fld	dword ptr ds:min_ratio
	fcomip	st, st(1)
	jb	1f
	fstp	st(0)
	jmp	player_step
1:
	push	esi
	push	edi
	push	ebx
	push	ebp
	sub	esp, F
	fstp	dword ptr [esp+0x178]
	mov	ebx, eax
	mov	ebp, edi
	lea	edi, [esp+0x10]
	call	snap_save
	call	one_step
	fld	dword ptr [ebx+0x20]
	fmul	st, st(0)
	fld	dword ptr [ebx+0x28]
	fmul	st, st(0)
	faddp	st(1), st
	fst	dword ptr [esp+0x17c]
	fld	dword ptr ds:min_walk_sq
	fcomip	st, st(1)
	fstp	st(0)
	jae	9f
	call	fwd_dot
	fld	dword ptr [esp+0x17c]
	fmul	dword ptr ds:half
	fcomip	st, st(1)
	fstp	st(0)
	jbe	9f
	lea	edi, [esp+0xc4]
	call	snap_save
	lea	esi, [esp+0x10]
	call	snap_load
	fld	dword ptr [esp+0x178]
	fld	dword ptr [ebx+0x20]
	fmul	st, st(1)
	fstp	dword ptr [ebx+0x20]
	fld	dword ptr [ebx+0x24]
	fmul	st, st(1)
	fstp	dword ptr [ebx+0x24]
	fld	dword ptr [ebx+0x28]
	fmul	st, st(1)
	fstp	dword ptr [ebx+0x28]
	fstp	st(0)
	call	one_step
	lea	esi, [esp+0x24]
	lea	edi, [ebx+0x20]
	mov	ecx, 3
	rep	movsd
	fld	dword ptr [ebx+0x44]
	fsub	dword ptr [esp+0x48]
	fld	dword ptr ds:min_climb_y
	fcomip	st, st(1)
	fstp	st(0)
	jae	8f
	call	fwd_dot
	fld	dword ptr [esp+0x17c]
	fmul	dword ptr ds:half
	fmul	dword ptr [esp+0x178]
	fcomip	st, st(1)
	fstp	st(0)
	jae	8f
	# keep the collision-free tread height while advancing xz by 1 / ratio
	fld1
	fdiv	dword ptr [esp+0x178]
	mov	edx, [ebx+4]
	fld	dword ptr [ebx+0x40]
	fsub	dword ptr [esp+0x44]
	fmul	st, st(1)
	fadd	dword ptr [esp+0x44]
	fst	dword ptr [ebx+0x40]
	fstp	dword ptr [edx+0x40]
	mov	eax, [ebx+0x44]
	mov	[edx+0x44], eax
	fld	dword ptr [ebx+0x48]
	fsub	dword ptr [esp+0x4c]
	fmul	st, st(1)
	fadd	dword ptr [esp+0x4c]
	fst	dword ptr [ebx+0x48]
	fstp	dword ptr [edx+0x48]
	fstp	st(0)
	jmp	9f
8:
	lea	esi, [esp+0xc4]
	call	snap_load
9:
	add	esp, F
	pop	ebp
	pop	ebx
	pop	edi
	pop	esi
	ret	4

one_step:
	push	dword ptr [esp+DT]
	mov	eax, ebx
	mov	edi, ebp
	call	player_step
	ret

# signed horizontal progress along walk direction, in st0
fwd_dot:
	fld	dword ptr [ebx+0x40]
	fsub	dword ptr [esp+0x48]
	fmul	dword ptr [ebx+0x20]
	fld	dword ptr [ebx+0x48]
	fsub	dword ptr [esp+0x50]
	fmul	dword ptr [ebx+0x28]
	faddp	st(1), st
	ret

# character state without its contact array, then the body position
snap_save:
	lea	esi, [ebx+0xc]
	mov	ecx, 26
	rep	movsd
	lea	esi, [ebx+0x84]
	mov	ecx, 15
	rep	movsd
	mov	esi, [ebx+4]
	add	esi, 0x40
	mov	ecx, 4
	rep	movsd
	ret

snap_load:
	lea	edi, [ebx+0xc]
	mov	ecx, 26
	rep	movsd
	lea	edi, [ebx+0x84]
	mov	ecx, 15
	rep	movsd
	mov	edi, [ebx+4]
	add	edi, 0x40
	mov	ecx, 4
	rep	movsd
	ret

	.balign	4
one:
	.float	1.0
min_step_k:
	.float	0.005625
min_ratio:
	.float	1.5
min_walk_sq:
	.float	1e-10
min_climb_y:
	.float	0.025
