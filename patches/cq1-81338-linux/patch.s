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

	.section .rate_scale_a,"ax"
	push	eax
	call	apply_rate
	add	esp, 4
	jmp	0x0872b777
	.fill	76, 1, 0x90

	.section .rate_scale_b,"ax"
	push	ebx
	call	apply_rate
	add	esp, 4
	jmp	0x087292c8
	.fill	76, 1, 0x90

	.section .step_retry,"ax"
	jmp	stair_step

	.section .rate_check,"ax"
	call	rate_check
	.fill	3, 1, 0x90

	.section .bullet_step,"ax"
	call	bullet_step
	.fill	15, 1, 0x90

	.section .path_tick4,"ax"
	call	path_tick4
	.fill	7, 1, 0x90

	.section .path_tick14,"ax"
	call	path_tick14
	.fill	7, 1, 0x90

	.section .conav_tick30,"ax"
	call	conav_tick30
	nop
	nop

	.section .fall_tick2_a,"ax"
	call	fall_tick2_a
	.fill	7, 1, 0x90

	.section .fall_tick2_b,"ax"
	call	fall_tick2_b
	.fill	7, 1, 0x90

	.section .loco_ticks,"ax"
	call	loco_ticks
	nop

	.section .gamepad_event,"ax"
	jmp	gamepad_event
	nop
	nop

	.section .loop_event,"ax"
	jmp	loop_event
	.fill	10, 1, 0x90

	.section .step_min_a,"ax"
	call	min_step_sq
	nop

	.section .step_min_b,"ax"
	call	min_step_sq
	nop

	.section .trigger_tick,"ax"
	call	trigger_due
	# jnz 0x0870ce4a
	.byte	0x75, 0x16
	nop
	nop

# library search path becomes runpath so the runtime's own sdl2 is preferred
	.section .library_path,"a"
	.long	0x1d

	# warmup keeps its own time up to 90 s
	.section .warm_clamp_p,"ax"
	jae	0x08a962a0

	.section .warm_clamp_r,"ax"
	jae	0x08a93740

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
	call	menu_bars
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

# battles sit on a black matte outside 16:9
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

# physics world fixed substep matches the active refresh period
bullet_step:
	push	eax
	push	ecx
	push	edx
	call	cur_rate
	cmp	eax, 30
	jne	1f
	mov	dword ptr [esp+0x1c], 0x3d088889
	jmp	2f
1:
	push	eax
	fld1
	fidiv	dword ptr [esp]
	pop	eax
	fstp	dword ptr [esp+0x1c]
2:
	mov	dword ptr [esp+0x18], 1
	pop	edx
	pop	ecx
	pop	eax
	fld	dword ptr [esp+0x28]
	ret

loco_ticks:
	push	eax
	push	ecx
	push	edx
	call	cur_rate
	push	eax
	fild	dword ptr [esp]
	pop	eax
	fmul	dword ptr ds:0x08ed309c
	fmul	dword ptr ds:0x08ed8524
	pop	edx
	pop	ecx
	pop	eax
	ret

# forward joystick and controller events from the main sdl event loop
loop_event:
	lea	eax, [edx-0x400]
	cmp	eax, 3
	jbe	0x0848f88f
	lea	eax, [edx-0x600]
	cmp	eax, 0x54
	jbe	0x0848f88f
	jmp	0x0848f720

	.section .cave_c,"ax"
# all worlds and ui follow display refresh, keeping 30 Hz constants at 30 Hz
cur_rate:
	mov	eax, ds:0x09192980
	test	eax, eax
	jz	9f
	mov	eax, [eax+4]
	test	eax, eax
	jz	9f
	mov	ecx, [eax+0x588]
	mov	edx, [eax+0x57c]
	shr	edx, 6
	cmp	ecx, edx
	jae	9f
	mov	edx, [eax+0x584]
	lea	ecx, [ecx+ecx*2]
	mov	eax, [edx+ecx*8+0x14]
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

apply_rate:
	push	ebx
	push	ecx
	push	edx
	mov	ebx, [esp+16]
	call	cur_rate
	fld	dword ptr [ebx+0xa4c]
	cmp	eax, 30
	jne	1f
	fld	dword ptr ds:0x08ed309c
	fst	dword ptr ds:0x09175f6c
	fmul	st, st(1)
	fstp	dword ptr [ebx+0xa3c]
	fld	dword ptr ds:0x08ecf968
	fdiv	st, st(1)
	fstp	dword ptr [ebx+0xa40]
	jmp	2f
1:
	push	eax
	fild	dword ptr [esp]
	fld1
	fdiv	st, st(1)
	fst	dword ptr ds:0x09175f6c
	fmul	st, st(2)
	fstp	dword ptr [ebx+0xa3c]
	fdiv	st, st(1)
	fstp	dword ptr [ebx+0xa40]
	pop	eax
2:
	fld	dword ptr [ebx+0xa50]
	fmul	st(1), st
	fxch	st(1)
	fstp	dword ptr [ebx+0xa44]
	mov	byte ptr [ebx+0xa54], 0
	fld1
	fadd	dword ptr ds:0x08f17788
	fxch	st(1)
	fucomip	st, st(1)
	fstp	st(0)
	mov	ecx, 2
	mov	edx, 8
	cmova	ecx, edx
	push	ecx
	xor	edx, edx
	mov	ecx, 30
	div	ecx
	pop	ecx
	imul	ecx, eax
	mov	[ebx+0xa34], ecx
	pop	edx
	pop	ecx
	pop	ebx
	ret

# flag a rate change so every world picks up a new display mode
rate_check:
	mov	eax, [esp+8]
	push	ecx
	push	edx
	push	eax
	call	cur_rate
	mov	ecx, eax
	pop	eax
	push	ecx
	fild	dword ptr [esp]
	fdiv	dword ptr [eax+0xa4c]
	fsub	dword ptr [eax+0xa40]
	fabs
	fld	dword ptr ds:0x08eca008
	fcomip	st, st(1)
	fstp	st(0)
	pop	ecx
	ja	1f
	mov	byte ptr [eax+0xa54], 1
1:
	pop	edx
	pop	ecx
	fld	dword ptr [esp+0xc]
	ret

# steps under 2.5 mm per 30 Hz tick are dropped, keep that speed at any rate
min_step_sq:
	fld	dword ptr ds:0x09175f6c
	fmul	st, st(0)
	fmul	dword ptr ds:min_step_k
	ret

min_step_k:
	.float	0.005625

	.section .cave_d,"ax"
# player trigger volumes sample overlaps at 30 Hz like the original game
trigger_due:
	push	ecx
	push	edx
	push	eax
	cmp	dword ptr [eax+0xa28], 1
	jbe	1f
	call	cur_rate
	xor	edx, edx
	mov	ecx, 30
	div	ecx
	mov	ecx, eax
	mov	eax, [esp]
	mov	eax, [eax+0xa28]
	xor	edx, edx
	div	ecx
	test	edx, edx
	jmp	2f
1:
	or	ecx, 1
2:
	pop	eax
	pop	edx
	pop	ecx
	ret

	.section .cave_c,"ax"
# scale tick-count thresholds by cur_rate / 30 so wall-clock timeouts hold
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

path_tick4:
	push	ecx
	mov	ecx, 4
	call	scale_ecx
	mov	eax, [ebx+0x74]
	add	eax, 1
	mov	[ebx+0x74], eax
	cmp	eax, ecx
	pop	ecx
	ret

path_tick14:
	push	ecx
	mov	ecx, 14
	call	scale_ecx
	mov	eax, [ebx+0x78]
	add	eax, 1
	mov	[ebx+0x78], eax
	cmp	eax, ecx
	pop	ecx
	ret

conav_tick30:
	push	eax
	push	ecx
	push	edx
	call	cur_rate
	mov	[ebx+0x28], eax
	pop	edx
	pop	ecx
	pop	eax
	ret

fall_tick2_a:
	push	ecx
	mov	ecx, 2
	call	scale_ecx
	mov	eax, [ebx+0x14]
	add	eax, 1
	mov	[ebx+0x14], eax
	cmp	eax, ecx
	pop	ecx
	ret

fall_tick2_b:
	push	ecx
	mov	ecx, 2
	call	scale_ecx
	mov	edx, [ebx+0x14]
	add	edx, 1
	mov	[ebx+0x14], edx
	cmp	edx, ecx
	pop	ecx
	ret

	.section .cave_d,"ax"
# smooth per-frame stair climb when a short step is pushed back by a step bevel
	.set	F, 0x190
	.set	P, F+12
stair_step:
	fld	dword ptr ds:0x08ed309c
	fdiv	dword ptr [esp+12]
	fld	dword ptr ds:min_ratio
	fcomip	st, st(1)
	jb	1f
	fstp	st(0)
	jmp	0x08a03670
1:
	push	esi
	push	edi
	push	ebx
	sub	esp, F
	fstp	dword ptr [esp+0x178]
	mov	ebx, [esp+P+4]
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
	fmul	dword ptr ds:0x08eca008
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
	fmul	dword ptr ds:0x08eca008
	fmul	dword ptr [esp+0x178]
	fcomip	st, st(1)
	fstp	st(0)
	jae	8f
	# keep collision-free tread height y_probe while advancing xz by 1 / ratio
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
	pop	ebx
	pop	edi
	pop	esi
	ret

one_step:
	mov	eax, [esp+P+8]
	mov	[esp+4], eax
	mov	eax, [esp+P+12]
	mov	[esp+8], eax
	mov	eax, [esp+P+16]
	mov	[esp+12], eax
	jmp	0x08a03670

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

	.section .cave_b,"ax"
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

	.section .cave_d,"ax"
# add a hotplugged controller once and reopen detached ones on reconnect
gamepad_event:
	cmp	dword ptr [edx], 0x653
	jne	5f
	mov	eax, [ebx+0xc]
	mov	ecx, [edx+8]
	cmp	dword ptr [ebx+0x118], -1
	jne	1f
	push	ecx
	sub	esp, 12
	mov	eax, ds:0x0917b4d8
	mov	[esp], eax
	mov	dword ptr [esp+4], 2
	call	0x08955480
	cmp	eax, 1
	jg	6f
	mov	eax, [esp+12]
	mov	[esp], eax
	call	0x08402120
	test	eax, eax
	jz	6f
	mov	eax, ds:0x0917b4d8
	mov	[esp], eax
	mov	dword ptr [esp+4], 0xa
	mov	eax, [esp+12]
	mov	[esp+8], eax
	call	0x089550a0
6:
	add	esp, 16
	jmp	0x089608c0
1:
	cmp	byte ptr [ebx+0x110], 0
	jne	4f
	cmp	ecx, [ebx+0x118]
	jne	4f
	push	esi
	push	ecx
	sub	esp, 8
	test	eax, eax
	jz	3f
	mov	[esp], eax
	call	0x08400cb0
	mov	dword ptr [ebx+0xc], 0
3:
	mov	eax, [esp+8]
	mov	[esp], eax
	call	0x08402120
	test	eax, eax
	jz	7f
	mov	eax, [esp+8]
	mov	[esp], eax
	call	0x084016b0
	test	eax, eax
	jz	7f
	mov	esi, eax
	mov	[ebx+0xc], esi
	mov	dword ptr [ebx+0x114], 2
	mov	[esp], esi
	call	0x08400f80
	test	eax, eax
	jz	7f
	mov	[esp], eax
	call	0x084011b0
	mov	[ebx+0x11c], eax
	mov	byte ptr [ebx+0x110], 1
7:
	add	esp, 8
	pop	ecx
	pop	esi
4:
	jmp	0x089608c0
5:
	mov	ecx, [ebx+0xc]
	test	ecx, ecx
	je	0x089608c0
	jmp	0x089608a3

	.balign	4
min_ratio:
	.float	1.5
min_walk_sq:
	.float	1e-10
min_climb_y:
	.float	0.025
	.section .cave_e,"ax"
# the bars take the backdrop of whichever in-game menu is drawing
# and stay black while no game runs, as nothing else draws there
menu_bars:
	mov	eax, [esi+0x3c]
	cmp	eax, [esp+4]
	je	9f
	mov	ecx, [esi+0x34]
	mov	edx, [esp+0x68]
	jmp	pause_bars
9:
	ret

pause_bars:
	pushad
	mov	ebp, edx
	mov	edi, ecx
	mov	ecx, 4
	mov	eax, ds:0x09182dd0
	test	eax, eax
	jz	1f
	sub	esp, 12
	mov	[esp], eax
	call	0x086041d0
	add	esp, 12
	mov	ecx, 4
	test	eax, eax
	jz	1f
	mov	eax, [eax+0x14]
	test	eax, eax
	jz	1f
	xor	ecx, ecx
2:
	cmp	ebx, [eax+ecx*4+0x14c]
	je	1f
	inc	ecx
	cmp	ecx, 6
	jb	2b
	cmp	dword ptr [eax+0xdc], 0
	je	9f
	sub	esp, 12
	call	0x085e8920
	add	esp, 12
	test	eax, eax
	jz	9f
	cmp	byte ptr [eax+0xdc], 0
	je	9f
	cmp	ebx, [eax+0xd8]
	jne	9f
	mov	ecx, 6
1:
	shl	ecx, 4
	add	ecx, offset menu_dim
	cmp	dword ptr [ecx+12], 0
	je	9f
	sub	esp, 76
	mov	[esp+0x18], ecx
	mov	[esp], ebp
	xor	eax, eax
	mov	[esp+4], eax
	mov	[esp+8], eax
	mov	eax, [esi+0x2c]
	mov	[esp+12], eax
	mov	eax, [esi+0x30]
	mov	[esp+16], eax
	call	0x08926c90
	xor	eax, eax
	call	bar_fill
	mov	eax, [esi+0x2c]
	sub	eax, edi
	call	bar_fill
	mov	[esp], ebp
	xor	eax, eax
	mov	[esp+4], eax
	mov	[esp+8], eax
	mov	eax, [esi+0x2c]
	mov	[esp+12], eax
	mov	eax, [esi+0x30]
	mov	[esp+16], eax
	call	0x08926d20
8:
	add	esp, 76
9:
	popad
	ret

	.section .cave_d,"ax"
# backdrop per gui slot, from stamp shop to sell screen
# the two pause screens draw none of their own
menu_dim:
	.long	0, 0, 0, 0x3f39999a
	.long	0, 0, 0, 0x3f39999a
	.long	0, 0, 0, 0
	.long	0, 0, 0, 0
	.long	0, 0, 0, 0x3f800000
	.long	0x3ecccccd, 0x3ecccccd, 0x3ecccccd, 0x3f800000
# the hud costume chooser comes last
	.long	0, 0, 0, 0x3f3d70a4

	.section .cave_f,"ax"
# scissor one bar at x = eax, then clear opaque backdrops and blend the rest
bar_fill:
	sub	esp, 44
	mov	[esp], ebp
	mov	[esp+4], eax
	mov	dword ptr [esp+8], 0
	mov	[esp+12], edi
	mov	eax, [esi+0x30]
	mov	[esp+16], eax
	call	0x08926d20
	mov	eax, [esp+0x48]
	mov	[esp], ebp
	cmp	dword ptr [eax+12], 0x3f800000
	je	1f
	mov	edx, ds:0x09192980
	mov	edx, [edx+0x130]
	mov	[esp+4], edx
	mov	edx, [ebp+0x12ec]
	mov	[esp+8], edx
	mov	dword ptr [esp+12], 0x08f13088
	mov	dword ptr [esp+16], 0
	mov	dword ptr [esp+20], 0
	mov	[esp+24], eax
	mov	dword ptr [esp+28], 0
	call	0x088ff7b0
	jmp	2f
1:
	mov	[esp+4], eax
	mov	dword ptr [esp+8], 1
	mov	dword ptr [esp+12], 0
	mov	dword ptr [esp+16], 0
	call	0x08926020
2:
	add	esp, 44
	ret
