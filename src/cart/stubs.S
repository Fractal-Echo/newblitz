# Small handlers the cart season's patches jump to (src/cart/season.c), and the entry the boot loader calls.
.set noreorder
.set noat

.section .text.entry, "ax"
.globl cs_entry
cs_entry:                       # 0x800E4700: the boot loader's jal (tools/rom_picker/cart32.asm)
    j     cart_init
    nop

.text
# League leaders (ovl_b 802FFED8, by j; its delay slot `addiu v1, v1, 0x1C` has run): team 31's stats are at record
# +0x704 (0x802EFDF4), not +0x368 where the game's 28-byte rows would put them. a3 the team, t1 the stat's offset.
.globl cs_fix_leaders_a
cs_fix_leaders_a:
    addiu $at, $zero, 31
    bne   $a3, $at, 1f
    nop
    lui   $v0, 0x802F
    addiu $v0, $v0, -0x20C
    addu  $v0, $v0, $t1
1:  lwc1  $f0, 0($v0)
    j     0x802FFEE0
    nop

# The same at ovl_b 802FFF88 (delay slot `addiu a1, a1, 1`): v1 the team, a2 the stat's offset.
.globl cs_fix_leaders_b
cs_fix_leaders_b:
    addiu $at, $zero, 31
    bne   $v1, $at, 1f
    nop
    lui   $v0, 0x802F
    addiu $v0, $v0, -0x20C
    addu  $v0, $v0, $a2
1:  lwc1  $f0, 0($v0)
    j     0x802FFF90
    nop

# Standings screen division menu (ovl_b 802FF480, in place of `jal 80279670`; its delay slot `addiu s1, s1, 1` has
# run, so the entry is s1 - 1): AFC East..West 220 down from 220 in 14 px steps, the NFC's from 98; x 70, z 96.0.
.globl cs_menu_pos
cs_menu_pos:
    addiu $t0, $s1, -1
    slti  $t1, $t0, 4
    bnez  $t1, 1f
    addiu $a1, $zero, 220
    addiu $t0, $t0, -4
    addiu $a1, $zero, 98
1:  sll   $t2, $t0, 4
    sll   $t3, $t0, 1
    subu  $t2, $t2, $t3          # 14 * row
    subu  $a1, $a1, $t2
    addiu $a0, $zero, 70
    j     0x80279670
    lui   $a2, 0x42C0            # 96.0f

# Team schedule screen (ovl_b 80301AF8, in place of `subu s2, t0, t1`, by jal; its delay slot `addu s0, zero, zero`
# has run): rows 1-11 in the left column, 12-22 on the right. s4 the week; row 1 New Season's week (the league block's
# first_week, +0x451: 0, or the first round's when the cart plays only the playoffs).
.globl cs_schedule_column
cs_schedule_column:
    lui   $t2, %hi(cs_league_space + 0x451)
    lbu   $t2, %lo(cs_league_space + 0x451)($t2)
    subu  $t2, $s4, $t2
    slti  $at, $t2, 11
    beqz  $at, 1f
    addiu $s6, $zero, 0x87
    b     2f
    addiu $fp, $zero, 0x1E
1:  addiu $s6, $zero, 0x18B
    addiu $fp, $zero, 0x10C
    addiu $t2, $t2, -11
2:  sll   $t1, $t2, 4
    subu  $t1, $t1, $t2          # 15 * row
    jr    $ra
    subu  $s2, $t0, $t1

# The schedule browser's UP (ovl_b 80301420, in place of `blez v0, .L80301458`, by jal; its delay slot `addiu v0, v0,
# -1` has run): v0 the entry less one, v1 the entry (s4 + 8 the team, s4 + 12 the week). Not under 0, nor, for the
# week, under New Season's (the league block's first_week, +0x451). Back to `j .L80301458; sw v0, 8(v1)`.
.globl cs_week_floor
cs_week_floor:
    subu  $at, $v1, $s4
    beqz  $at, 1f
    move  $at, $zero
    lui   $at, %hi(cs_league_space + 0x451)
    lbu   $at, %lo(cs_league_space + 0x451)($at)
1:  slt   $at, $v0, $at
    jr    $ra
    addu  $v0, $v0, $at

# New Season's `week = 0` after team select (main 80263BBC, `sb zero, -0x90F(at)`, by jal; its delay slot
# `sw zero, 0x10(sp)` has run): the league block's first_week (+0x451; season.c checks the offset): 0, or the first
# round's week when the cart plays only the playoffs. v0 is the chosen team, stored next: a league's (repeat, +0x58C)
# becomes its own slot, the highest, which the playoff field names (team select may leave a lower repeat).
.globl cs_week_start
cs_week_start:
    lui   $t1, %hi(cs_league_space)
    addiu $t1, $t1, %lo(cs_league_space)
    lbu   $t0, 0x451($t1)
    lui   $at, 0x802F
    sb    $t0, -0x90F($at)
    lbu   $t1, 0x58C($t1)        # repeat: a league's team count, its teams through the slots (0: none)
    beqz  $t1, 2f
1:  addu  $t0, $v0, $t1          # the team's highest slot
    slti  $t0, $t0, 32
    bnezl $t0, 1b
    addu  $v0, $v0, $t1
2:  jr    $ra
    nop

# The season record's reset (main 80263AEC, in place of `lw ra, 0x14(sp)`, by j; its delay slot `lw s0, 0x10(sp)` has
# run): the cart season's own reset, then the function's epilogue.
.globl cs_new_season_tail
cs_new_season_tail:
    addiu $sp, $sp, -0x20
    sw    $v0, 0x10($sp)
    jal   cs_new_season
    nop
    lw    $v0, 0x10($sp)
    addiu $sp, $sp, 0x20
    lw    $ra, 0x14($sp)
    jr    $ra
    addiu $sp, $sp, 0x18

# A playoff cart's VS banner (main 8024B834, `sltiu v0, a3, 0x14` -> `j cs_vs_round`, from the league block's boot
# patches; the delay slot's `lui a0` is overwritten here): weeks 17-21 show the league block's vs_names[week - 17]
# (a printf format like the game's, "\x1b%dj\x1b%dc" then the round's name). a3 the week, a1 (6) is set; on to the
# game's printf call, whose delay slot sets a2.
.globl cs_vs_round
cs_vs_round:
    addiu $t0, $a3, -17
    sll   $t1, $t0, 4
    sll   $t0, $t0, 3
    addu  $t0, $t0, $t1          # 24 * round
    lui   $a0, %hi(cs_league_space + 0x454)
    addiu $a0, $a0, %lo(cs_league_space + 0x454)
    j     0x8024B850
    addu  $a0, $a0, $t0

# A playoff cart's season menu header (main 80259A04, `addiu t0, t0, 1` -> `jal cs_header_round`, from the boot
# patches, which also make the format "... in the %s"): t0 the week -> its name (league block week_names, 14 each).
# The jal's delay slot `sw v0, 0x10(sp)` has run; back to the game's printf call, whose delay slot stores t0.
.globl cs_header_round
cs_header_round:
    sll   $t1, $t0, 4
    sll   $t0, $t0, 1
    subu  $t0, $t1, $t0          # 14 * week
    lui   $t1, %hi(cs_league_space + 0x2DC)
    addiu $t1, $t1, %lo(cs_league_space + 0x2DC)
    jr    $ra
    addu  $t0, $t0, $t1
