; Co-op Season on carts (Export → Co-op Season; docs/COOP_SEASON.md). Not built by build.sh: assemble with
;   armips coop.asm
; and the words of coop_move.bin, coop_init.bin and coop_cs.bin are the arrays in src/game/export_rom.cpp
; (patch_options), which checks every word it covers against the game's own first.
;
; Where they live, all libultra code the game links but never calls or names (no jal, j, %hi/%lo or data word
; anywhere in the ROM): guRandom (boot 0x8001D400, 0x30 bytes), guScaleF (0x8001D710, 0x60) and alAudioFrame
; (0x8001B35C, 0x1B0; the game's audio runs on n_alAudioFrame).
;
; Calls into them, each replacing one word of main:
;   0x802637A4  jal 0x80248F58  -> jal coop_cs     (Season setup: Controller Select before the game)
;   0x802637D8  lui at, 0x802F  -> jal coop_back   (Season setup, after humans = 1: its result, or coop_init)
;   0x80266090  slti v0, s2, 2  -> jal coop_move   (Controller Select's right move; 0x80266094 becomes a nop)
; and two branches that make Season give the CPU's slots Arcade's "press start to join in" (export_rom.cpp).

.n64

GAME_MODE   equ 0x8028B998      ; 2 = Season
HUMANS      equ 0x802EA418      ; a bit per slot; 0x802E94E8 is its copy
FOUR        equ 0x80283BE8      ; four-player flag
SLOTS       equ 0x8002AD94      ; the port in each slot, a word each
CONT_COUNT  equ 0x800311F8      ; byte: controllers the game found
coop_init_vram equ 0x8001D710
CS_SLOTS    equ 0x802942A0      ; Controller Select: the port in each slot (-1 none); 0x8029429C taken slots;
                                ; 0x802942B0 each port's position (0 left, 1 middle, 2 right)

.create "coop_move.bin", 0x8001D400
.org 0x8001D400
; coop_move: Controller Select's right move, v0 = s2 < 2 and s2 += v0; in Season only from the left to the middle.
coop_move:
    slti  v0, s2, 2
    lui   t0, hi(GAME_MODE)
    lw    t0, lo(GAME_MODE)(t0)
    addiu t1, zero, 2
    bne   t0, t1, @@add
    nop
    slti  v0, s2, 1
@@add:
    jr    ra
    addu  s2, s2, v0
.if . > 0x8001D430
.error "coop_move is past guRandom"
.endif
.close

.create "coop_init.bin", 0x8001D710
.org 0x8001D710
; coop_init: Controller Select's state as if it had run with player 1's controller (s0) alone on the left, so the
; START join's Controller Select opens with that icon where it belongs.
coop_init:
    lui   t0, hi(CS_SLOTS)
    addiu t0, t0, lo(CS_SLOTS)
    addiu t1, zero, -1
    sw    s0, 0x0(t0)
    sw    t1, 0x4(t0)
    sw    t1, 0x8(t0)
    sw    t1, 0xC(t0)
    addiu t1, zero, 1
    sw    t1, -0x4(t0)          ; slot 0 taken
    sw    t1, 0x10(t0)          ; every controller in the middle
    sw    t1, 0x14(t0)
    sw    t1, 0x18(t0)
    sw    t1, 0x1C(t0)
    sll   t2, s0, 2
    addu  t2, t2, t0
    jr    ra
    sw    zero, 0x10(t2)        ; but player 1's, on the left
.if . > 0x8001D770
.error "coop_init is past guScaleF"
.endif
.close

.create "coop_cs.bin", 0x8001B35C
.org 0x8001B35C
; coop_cs: the clean slate the call made; then, with two or more controllers, Controller Select (the CPU's side
; closed by coop_move) and its result kept for coop_back; the shutters closed again; then the clean slate again (as
; Arcade's flow, and the app).
coop_cs:
    addiu sp, sp, -0x18
    sw    ra, 0x14(sp)
    jal   0x80248F58            ; what the call replaced
    nop
    lui   t0, hi(RESULT)
    sw    zero, lo(RESULT)(t0)  ; no result yet
    lui   t0, hi(CONT_COUNT)
    lbu   t0, lo(CONT_COUNT)(t0)
    sltiu t0, t0, 2
    bnez  t0, @@out             ; one controller: as before
    nop
    jal   0x80261EBC            ; the shutters, made closed (create_plates), as Arcade first
    nop
    jal   0x80265150            ; Controller Select: v0 1 go, -1 back
    nop
    addiu t0, zero, 1
    bne   v0, t0, @@clean       ; back: one player
    lui   t0, hi(HUMANS)
    lw    t1, lo(HUMANS)(t0)
    andi  t2, t1, 3
    beqz  t2, @@clean           ; nobody on the left
    xor   t3, t1, t2
    bnez  t3, @@clean           ; somebody on the right (coop_move doesn't let them)
    lui   t0, hi(RESULT)
    addiu t0, t0, lo(RESULT)
    lui   t2, hi(SLOTS)
    lw    t3, lo(SLOTS)(t2)
    sw    t3, 4(t0)
    lw    t3, (lo(SLOTS) + 4)(t2)
    sw    t3, 8(t0)
    lw    t3, (lo(SLOTS) + 8)(t2)
    sw    t3, 12(t0)
    lw    t3, (lo(SLOTS) + 12)(t2)
    sw    t3, 16(t0)
    sw    t1, 0(t0)             ; humans last: the result is in
@@clean:
    jal   0x802741B0            ; drawing on, for
    addiu a0, zero, 1
    jal   0x80261CB4            ; the shutters closed again, as the setup had them (Go leaves them open: then the
    nop                         ; VS screen stays covered and the first play closes them over the kickoff)
    jal   0x802741B0            ; drawing off, as Controller Select left it
    addu  a0, zero, zero
    jal   0x8025A3EC            ; what Arcade does after it
    nop
    jal   0x80248F58            ; the clean slate again
    nop
@@out:
    lw    ra, 0x14(sp)
    jr    ra
    addiu sp, sp, 0x18

; coop_back: after the setup wrote humans = 1 (and its copy, in this jal's delay slot): Controller Select's sides,
; or else coop_init.
coop_back:
    lui   t0, hi(RESULT)
    addiu t0, t0, lo(RESULT)
    lw    t1, 0(t0)
    beqz  t1, @@init
    lui   t2, hi(HUMANS)
    sw    t1, lo(HUMANS)(t2)
    sw    t1, -0x6B18(t2)       ; 0x802E94E8, the copy, as Controller Select writes it
    lui   t2, hi(FOUR)
    addiu t3, zero, 1
    sw    t3, lo(FOUR)(t2)
    lui   t2, hi(SLOTS)
    lw    t3, 4(t0)
    sw    t3, lo(SLOTS)(t2)     ; the slot table, as Controller Select left it
    lw    t3, 8(t0)
    sw    t3, (lo(SLOTS) + 4)(t2)
    lw    t3, 12(t0)
    sw    t3, (lo(SLOTS) + 8)(t2)
    lw    t3, 16(t0)
    jr    ra
    sw    t3, (lo(SLOTS) + 12)(t2)
@@init:
    j     coop_init_vram
    nop

RESULT:
    .word 0, 0, 0, 0, 0         ; humans (0: none this game), then the slot table
.if . > 0x8001B50C
.error "coop_cs is past alAudioFrame"
.endif
.close

