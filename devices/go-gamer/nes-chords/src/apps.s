; ---------------------------------------------------------------------------
; apps.s - the boot menu, the save memory, and the builder apps.
; Included from chords.s; shares its sound engine, NMI and helpers.
;
; Everything made in a builder lives in battery save RAM ($6000), and
; Chord Box lists it next to its own options, by name (16 of each).
; ---------------------------------------------------------------------------

; ---------------------------------------------------------------- save RAM
NM_LEN  = 10            ; letters in a name
GD_PLANTS = 16          ; garden toy: plants at once (one per pair of columns)
NM_SIZE = NM_LEN + 1    ; and its end marker

.segment "SAVE"
sv_magic:   .res 4      ; "CBX4" once set up
            .res $200 - 4  ; (older saves, CBX2/CBX3, sit here and are read once)
ua_len:     .res NUM_SLOTS          ; arp builder: length of each arp (1..16 steps)
ua_steps:   .res NUM_SLOTS*16       ; 16 steps each: 0 rest, 1..6 = chord tone k+1
ud_steps:   .res NUM_SLOTS*16       ; drum builder: 16 steps of DR_ bits
ub_steps:   .res NUM_SLOTS*16       ; bass builder: 16 steps: 0 rest, 1..6 (bass_k)
us_len:     .res NUM_SLOTS          ; song builder: bars in each song (1..16)
us_steps:   .res NUM_SLOTS*16       ; 16 bars: 0 keep, 1..8 = d-pad chord (I..I up)
up_duty:    .res NUM_SLOTS          ; sound designer: MY SOUND 1-16
up_peak:    .res NUM_SLOTS
up_sust:    .res NUM_SLOTS
up_rate:    .res NUM_SLOTS
up_fx:      .res NUM_SLOTS
sv_tempo:   .res 1      ; shared by every app
sv_names:   .res NM_SIZE*NUM_SLOTS*5 ; names: arps, beats, basses, songs, sounds
ud_len:     .res NUM_SLOTS          ; (added in CBX5) steps in each beat
ub_len:     .res NUM_SLOTS          ;   and bass line
ua_spd:     .res NUM_SLOTS          ;   speed: 0 1/4, 1 1/8, 2 1/16, 3 1/32
ub_spd:     .res NUM_SLOTS
ud_spd:     .res NUM_SLOTS          ;   beats: 0 half, 1 same, 2 double
sv_end:

; where the older (4-slot) saves kept things
OLD       = $6000
OLD_NAMES = OLD + 289

.segment "BSS"
app_sel:    .res 1
bd_kind:    .res 1      ; 0 arp builder, 1 drum builder
bd_slot:    .res 1
bd_cur:     .res 1      ; cursor: step 0..15
bd_row:     .res 1      ;         row 0..5 (top first)
bd_dcur:    .res 1      ; where the cursor is drawn
bd_drow:    .res 1
bd_play:    .res 1
bd_ph:      .res 1      ; playhead step drawn ($FF: none)
bd_dirty:   .res 2      ; grid columns to redraw (bit per step)
bd_bheld:   .res 1
bd_bused:   .res 1
bd_bar:     .res 1
bd_lastbp:  .res 1
bd_chord:   .res 1
bd_stat:    .res 1      ; status fields to redraw
bd_tmp:     .res 1
bd_rows:    .res 1
bd_mono:    .res 1      ; one note per step (arp, bass, song) or hits (drums)
b_t:        .res 1      ; bass line: ticks into the 16th
b_step:     .res 1
b_run:      .res 1      ; the bass line that is running (0: waiting for a bar)
vis_bar:    .res 1
sd_line:    .res 1      ; sound designer: line
sd_tmpi:    .res 1
sd_dline:   .res 1
mt_beats:   .res 1      ; metronome
mt_beat:    .res 1
mt_t:       .res 1
mt_click:   .res 1
mt_tone:    .res 1
mt_toneon:  .res 1
mt_dbeat:   .res 1
mt_sel:     .res 1
mt_dsel:    .res 1
MT_LINES = 6
.segment "ZEROPAGE"
bd_p:       .res 2      ; this builder's steps in the save RAM
gd_tp:      .res 2      ; garden: a shape's tiles
.segment "BSS"
bd_col:     .res 1
q_y:        .res 1
bd_cnt:     .res 1
bd_keys:    .res 1      ; the d-pad presses while B is held
bd_xon:     .res 1      ; the hold-B d-pad icon: shown
bd_xrow:    .res 1      ;   next row of it to draw (7: done)
nm_on:      .res 1      ; naming: 1 while the name editor is open
nm_idx:     .res 1      ; which name (kind*16 + slot)
nm_cur:     .res 1      ; letter 0..9
nm_dirty:   .res 1
nm_row:     .res 1      ; where the name is shown
nm_col:     .res 1
nm_buf:     .res NM_LEN
nm_hrow:    .res 1      ; where "START: DONE" goes
nm_hcol:    .res 1
pg_on:      .res 1      ; an app's settings page is open
pg_k:       .res 1      ; 0-3 builders, 4 sound designer
pg_sel:     .res 1
pg_dsel:    .res 1
gd_st:      .res GD_PLANTS  ; garden plants: 0 none, 1 growing, 2 grown, 3 fading
gd_kvs:     .res GD_PLANTS  ; its shape
gd_x:       .res GD_PLANTS  ; its pair of columns
gd_n:       .res GD_PLANTS  ; cells drawn
gd_age:     .res GD_PLANTS
gd_occ:     .res 16         ; per pair of columns: plant + 1, or 0
gd_attr:    .res 64         ; the screen's colour table
gd_pend:    .res 1
gd_kind:    .res 1
gd_kv:      .res 1
gd_w:       .res 1
gd_p:       .res 1
gd_pl:      .res 1
gd_id:      .res 1
gd_i:       .res 1
gd_i2:      .res 1
gd_t:       .res 1
gd_tmp:     .res 1
gd_mask:    .res 1
gd_ai:      .res 1
gd_cnt:     .res 1
gd_clock:   .res 1
gd_col:     .res 1
gd_tile:    .res 1
gd_ground:  .res 1      ; the row plants stand on (Garden app 24, Chord Box 17)
cb_gd:      .res 1      ; 1: the plants are Chord Box's (its colours, its screen)
cb_attr:    .res 24     ; Chord Box: colours of the garden rows (attribute rows 2..4)

AB_ROWS   = 6
GRID_ROW  = 8           ; top grid row on screen
GRID_COL  = 8
PH_ROW    = GRID_ROW - 1
CUR_ROW   = GRID_ROW + AB_ROWS
STAT_ROW  = 4
SPD_ROW   = 6           ; steps and speed
T_ON      = G_CELL_ON   ; grid cells (tools/gen.py); the cursor is an
T_OFF     = G_CELL_OFF  ; outlined cell

.segment "CODE2"

; ---------------------------------------------------------------- MMC1 boot
; Runs from either 16 KB half, so the same bytes are placed at $BF00 and
; $FF00: whichever half the mapper starts with, this sets 32 KB mode.
.macro MMC1_STUB
    sei
    cld
    ldx #$FF
    txs
    lda #$80
    sta $8000               ; reset the mapper's shift register
    lda #$02                ; control: vertical mirroring, 32 KB PRG, 8 KB CHR
    sta $8000
    lsr a
    sta $8000
    lsr a
    sta $8000
    lsr a
    sta $8000
    lsr a
    sta $8000
    lda #0                  ; CHR bank 0
    sta $A000
    sta $A000
    sta $A000
    sta $A000
    sta $A000
    sta $E000               ; PRG bank 0, save RAM enabled
    sta $E000
    sta $E000
    sta $E000
    sta $E000
    jmp reset
.endmacro

; ---------------------------------------------------------------- helpers
; first boot (or a fresh save): fill the save RAM with starter patterns
sram_check:
    ldx #3
:   lda sv_magic,x
    cmp sv_tag,x
    bne @init
    dex
    bpl :-
    rts
@init:
    ldx #2                  ; CBX4: all there but steps and speeds
:   lda sv_magic,x
    cmp sv_tag,x
    bne @older
    dex
    bpl :-
    lda sv_magic+3
    cmp #'4'
    bne @older
    jmp @tag
@older:
    lda #0                  ; tmp2: '2' or '3' for an older save, else 0
    sta tmp2
    ldx #2
:   lda sv_magic,x
    cmp sv_tag,x
    bne @fresh
    dex
    bpl :-
    lda sv_magic+3
    cmp #'2'
    beq :+
    cmp #'3'
    bne @fresh
:   sta tmp2
@fresh:
    lda #0                  ; clear $6200-$6FFF
    sta ptr2
    tay
    ldx #$62
@z: stx ptr2+1
:   sta (ptr2),y
    iny
    bne :-
    inx
    cpx #$70
    bne @z
    ldx #0                  ; the first four of each: from the old save,
@blk:                       ; or the starters
    lda sv_blocks,x
    sta ptr2
    lda sv_blocks+1,x
    sta ptr2+1
    lda sv_blocks+3,x
    ldy tmp2
    beq :+
    lda sv_blocks+5,x
:   sta ptr
    lda sv_blocks+4,x
    ldy tmp2
    beq :+
    lda sv_blocks+6,x
:   sta ptr+1
    ldy sv_blocks+2,x
:   dey
    lda (ptr),y
    sta (ptr2),y
    tya
    bne :-
    txa
    clc
    adc #7
    tax
    cpx #SV_NBLOCKS*7
    bne @blk
    ldx #4                  ; the rest start empty, with a plain sound
:   lda #8
    sta ua_len,x
    lda #4
    sta us_len,x
    lda def_up+0
    sta up_duty,x
    lda def_up+4
    sta up_peak,x
    lda def_up+8
    sta up_sust,x
    lda def_up+12
    sta up_rate,x
    inx
    cpx #NUM_SLOTS
    bne :-
    lda #0                  ; names: MY ARP 1 ... MY SND 16
    sta tmp3
@name:
    lda tmp3
    jsr nm_ptr
    lda tmp3
    lsr a
    lsr a
    lsr a
    lsr a
    tax
    lda nmp_lo,x
    sta ptr2
    lda nmp_hi,x
    sta ptr2+1
    ldy #0
:   lda (ptr2),y
    beq :+
    sta (ptr),y
    iny
    bne :-
:   lda tmp3
    and #15
    clc
    adc #1
    cmp #10
    bcc :+
    sbc #10
    tax
    lda #'1'
    sta (ptr),y
    iny
    txa
:   ora #'0'
    sta (ptr),y
    iny
    lda #0
    sta (ptr),y
    inc tmp3
    lda tmp3
    cmp #NUM_SLOTS*5
    bne @name
    lda tmp2                ; a CBX3 save: keep its names too
    cmp #'3'
    bne @tag
    lda #<OLD_NAMES
    sta ptr2
    lda #>OLD_NAMES
    sta ptr2+1
    lda #0
    sta tmp3
@old:
    lda tmp3                ; old name k*4+s -> new k*16+s
    and #$1C
    asl a
    asl a
    sta tmp4
    lda tmp3
    and #3
    ora tmp4
    jsr nm_ptr
    ldy #0
:   lda (ptr2),y
    sta (ptr),y
    iny
    cpy #NM_SIZE
    bne :-
    lda ptr2
    clc
    adc #NM_SIZE
    sta ptr2
    bcc :+
    inc ptr2+1
:   inc tmp3
    lda tmp3
    cmp #20
    bne @old
@tag:
    jsr sv_init5
    ldx #3
:   lda sv_tag,x
    sta sv_magic,x
    dex
    bpl :-
    rts

; the CBX5 additions: every beat and bass line 16 steps, at normal speed
sv_init5:
    ldx #NUM_SLOTS-1
:   lda #16
    sta ud_len,x
    sta ub_len,x
    lda #2
    sta ua_spd,x
    sta ub_spd,x
    lda #1
    sta ud_spd,x
    dex
    bpl :-
    rts

render_off:
    jsr wait_nmi
    lda #0
    sta PPUMASK
    sta PPUCTRL             ; (and no NMI while we write)
    rts

render_on:
    jsr wait_nmi_off
    lda #0
    sta PPUSCROLL
    sta PPUSCROLL
    lda #$80
    ora ppu_bg
    sta PPUCTRL
    lda #%00001010
    sta PPUMASK
    rts

; NMI is off: wait for vblank by polling
wait_nmi_off:
    bit PPUSTATUS
:   bit PPUSTATUS
    bpl :-
    rts

; rendering off: clear nametable 0 and its attributes
clear_nt:
    lda PPUSTATUS
    lda #$20
    sta PPUADDR
    lda #$00
    sta PPUADDR
    ldx #4
    ldy #0
:   sta PPUDATA
    iny
    bne :-
    dex
    bne :-
    rts

; rendering off: draw records (row, col, "text", 0 ... $FF) at ptr
draw_records:
    ldy #0
@rec:
    lda (ptr),y
    cmp #$FF
    beq @done
    sta tmp                 ; row
    iny
    lda (ptr),y
    sta tmp2                ; col
    iny
    lda tmp
    lsr a
    lsr a
    lsr a
    ora #$20
    sta PPUADDR
    lda tmp
    asl a
    asl a
    asl a
    asl a
    asl a
    ora tmp2
    sta PPUADDR
@ch:
    lda (ptr),y
    iny
    cmp #0
    beq @rec
    sec
    sbc #$20
    sta PPUDATA
    jmp @ch
@done:
    rts

; queue tile A at row X, column Y (written in the next NMI)
q_tile:
    sty q_y
    ldy gq_n
    cpy #GQ_SIZE
    bcs @r
    sta gq_t,y
    txa
    lsr a
    lsr a
    lsr a
    ora #$20
    sta gq_hi,y
    txa
    asl a
    asl a
    asl a
    asl a
    asl a
    ora q_y
    sta gq_lo,y
    inc gq_n
@r: ldy q_y
    rts

; queue the string at ptr at row X, column Y
q_str:
    stx bd_col
    sty tmp3
    ldy #0
:   lda (ptr),y
    beq @r
    sec
    sbc #$20
    sty tmp4
    ldx bd_col
    ldy tmp3
    jsr q_tile
    inc tmp3
    ldy tmp4
    iny
    bne :-
@r: rts

; queue A (0..255) as 3 digits, right-aligned with spaces, at row X col Y
q_num3:
    pha
    jsr sb_reset
    pla
    jsr sb_num
    lda #0
    ldy sblen
    sta sb,y
:   lda sblen               ; pad to 3 on the left
    cmp #3
    bcs :+
    ldy #2
    lda sb+1
    sta sb+2
    lda sb
    sta sb+1
    lda #' '
    sta sb
    inc sblen
    jmp :-
:   lda #0
    sta sb+3
    lda #<sb
    sta ptr
    lda #>sb
    sta ptr+1
    rts                     ; (caller then does q_str)

; write the queue to the PPU (from the NMI, or with rendering off)
q_flush:
    lda gq_n
    beq @r
    lda PPUSTATUS
    ldx #0                  ; in order: a later write to the same place wins
:   lda gq_hi,x
    sta PPUADDR
    lda gq_lo,x
    sta PPUADDR
    lda gq_t,x
    sta PPUDATA
    inx
    cpx gq_n
    bne :-
    lda #0
    sta gq_n
@r: rts

; ---------------------------------------------------------------- shared
; boot: the sounds and the tempo from the save RAM
load_shared:
    ldx #NUM_BUILTIN_PATCHES-1
:   lda p_duty_rom,x
    sta p_duty,x
    lda p_peak_rom,x
    sta p_peak,x
    lda p_sust_rom,x
    sta p_sust,x
    lda p_rate_rom,x
    sta p_rate,x
    lda p_fx_rom,x
    sta p_fx,x
    dex
    bpl :-
    ldx #NUM_SLOTS-1
:   jsr sd_load
    dex
    bpl :-
    lda sv_tempo
    cmp #TEMPO_MIN
    bcc :+
    cmp #TEMPO_MAX+1
    bcs :+
    sta tempo
:   jmp set_tinc

; my sound X (0-15) from the save RAM into the sound tables
sd_load:
    lda up_duty,x
    sta p_duty+NUM_BUILTIN_PATCHES,x
    lda up_peak,x
    sta p_peak+NUM_BUILTIN_PATCHES,x
    lda up_sust,x
    sta p_sust+NUM_BUILTIN_PATCHES,x
    lda up_rate,x
    sta p_rate+NUM_BUILTIN_PATCHES,x
    lda up_fx,x
    sta p_fx+NUM_BUILTIN_PATCHES,x
    rts

; ---------------------------------------------------------------- players
; MY SONG: the d-pad chords of the song, one bar each (live playing wins)
; A = 0 (off) or 1-4
song_set:
    sta song_sel
    lda #0
    sta song_bar
    lda song_sel
    bne song_play_bar
    lda dir                 ; off: let the last chord go
    bne :+
    jmp chord_off
:   rts

song_tick:
    lda vis_mode
    beq :+
    jsr vis_tick
:   lda song_sel
    beq @r
    lda beat_pos            ; a new bar
    bne @r
    inc song_bar
    ldx song_sel
    lda us_len-1,x
    cmp song_bar
    beq :+
    bcs song_play_bar
:   lda #0
    sta song_bar
    jmp song_play_bar
@r: rts

song_play_bar:
    lda dir                 ; a chord held: it wins
    bne @r
    lda song_sel
    sec
    sbc #1
    asl a
    asl a
    asl a
    asl a
    ora song_bar
    tax
    lda us_steps,x
    beq @r                  ; 0: keep the chord going
    pha
    lda glide_on            ; A held: crossfade into it
    sta fade_now
    pla
    jmp apply_dir
@r: rts

; MY BASS: the triangle plays the line, in 16ths, on the chord's tones
bass_tick:
    lda bass_sel
    bne :+
    sta b_run
    rts
:   cmp b_run               ; a new line starts on the next bar
    beq @going
    lda beat_pos
    bne @r
    lda bass_sel
    sta b_run
    lda #0
    sta b_t
    sta b_step
    beq @play
@going:
    inc b_t
    ldx bass_sel            ; its speed
    ldy ub_spd-1,x
    lda b_t
    cmp spd_ticks,y
    bcc @r
    lda #0
    sta b_t
    inc b_step
    lda b_step              ; and its number of steps
    cmp ub_len-1,x
    bcc @play
    lda #0
    sta b_step
@play:
    lda gate
    beq @r
    lda bass_sel
    sec
    sbc #1
    asl a
    asl a
    asl a
    asl a
    ora b_step
    tax
    lda ub_steps,x
    bne :+
    jmp tri_off             ; a rest
:   tax
    ldy bass_k-1,x          ; chord tone above the root, then the octave
    lda seq,y
    sec
    sbc seq
    clc
    adc bassm
    clc
    adc bass_oct-1,x
    jmp tri_on
@r: rts

; garden visualizer: it plays itself, a new chord every 2 bars
vis_tick:
    lda beat_pos
    bne @r
    inc vis_bar
    lda vis_bar
    and #1
    bne @r
    lda dir
    bne @r
    jsr g_rand              ; next chord: a likely step from this one
    and #3
    sta tmp
    lda bd_chord
    asl a
    asl a
    ora tmp
    tax
    lda vis_next,x
    sta bd_chord
    tax
    lda vis_dirs,x
    jmp apply_dir
@r: rts

; ---------------------------------------------------------------- garden
; A quiet toy: each button grows something somewhere along the ground.
; Up a tree, Down a bush, Left grass and ferns, Right mushrooms, A flowers,
; B a sunflower. When the ground is full the oldest plant fades away to
; make room. Start: settings (clear the garden, exit).
GD_GROUND = 24              ; the ground line's row; plants stand on it

garden_toy:
    lda #GD_GROUND
    sta gd_ground
    lda #0
    sta pg_on
    sta gd_pend
    ldx #GD_PLANTS-1
:   sta gd_st,x
    sta gd_occ,x
    dex
    bpl :-
    ldx #63
:   sta gd_attr,x
    dex
    bpl :-
    lda #5
    sta pg_k
    jsr gd_screen
@loop:
    jsr wait_nmi
    jsr read_pad
    lda pg_on
    beq :+
    jsr pg_input
    jmp @loop
:   jsr gd_input
    jsr g_rand                  ; (time stirs the randomness)
    jsr gd_tick
    jmp @loop

; draw the garden screen (rendering is off)
gd_screen:
    lda PPUSTATUS
    lda #$3F
    sta PPUADDR
    lda #$00
    sta PPUADDR
    ldx #0
:   lda gd_pal,x
    sta PPUDATA
    inx
    cpx #16
    bne :-
    lda #<gd_text
    sta ptr
    lda #>gd_text
    sta ptr+1
    jsr draw_records
    lda #>($2000 + GD_GROUND*32)
    sta PPUADDR
    lda #<($2000 + GD_GROUND*32)
    sta PPUADDR
    lda #G_GROUND_T
    ldx #32
:   sta PPUDATA
    dex
    bne :-
    lda #$23                    ; colours, by pairs of columns
    sta PPUADDR
    lda #$C0
    sta PPUADDR
    ldx #0
:   lda gd_attr,x
    sta PPUDATA
    inx
    cpx #64
    bne :-
    lda #0                      ; every plant as far as it has grown
    sta gd_id
@pl:
    ldx gd_id
    lda gd_st,x
    beq @nx
    lda #0
    sta gd_i
@tl:
    ldx gd_id
    lda gd_i
    cmp gd_n,x
    bcs @nx
    tay
    lda #$FF
    jsr gd_put
    jsr q_flush
    inc gd_i
    jmp @tl
@nx:
    inc gd_id
    lda gd_id
    cmp #GD_PLANTS
    bne @pl
    jmp render_on

gd_input:
    lda pad_new
    and #BTN_START
    beq :+
    jmp pg_open
:   ldx #5
@b: lda pad_new
    and gd_btn,x
    beq :+
    txa
    pha
    jsr gd_plant
    pla
    tax
:   dex
    bpl @b
    rts

; A = kind: grow one somewhere free
gd_plant:
    sta gd_kind
    jsr g_rand                  ; which one of its kind
    and #7
    ldx gd_kind
:   cmp toy_nvar,x
    bcc :+
    sbc toy_nvar,x
    jmp :-
:   clc
    adc toy_first,x
    tay
    lda cb_gd                   ; Chord Box's garden is 7 rows high:
    beq :+                      ; a tall one becomes its kind's first
    lda shp_h,y
    cmp #8
    bcc :+
    ldy toy_first,x
:   sty gd_kv
    lda shp_w,y
    sta gd_w
    jsr g_rand                  ; where: from a random spot, the first that fits
    and #15
    sta gd_p
    ldy #16
@try:
    ldx gd_p
    lda gd_occ,x
    bne @no
    lda gd_w
    cmp #2
    bcc @fit
    cpx #15
    bcs @no
    lda gd_occ+1,x
    beq @fit
@no:
    inx
    txa
    and #15
    sta gd_p
    dey
    bne @try
    lda gd_kind                 ; full: the oldest fades to make room
    clc
    adc #1
    sta gd_pend
    jmp gd_fade_oldest
@fit:
    ldx #0                      ; a free plant
:   lda gd_st,x
    beq :+
    inx
    cpx #GD_PLANTS
    bne :-
    rts
:   stx gd_id
    lda gd_kv
    sta gd_kvs,x
    lda gd_p
    sta gd_x,x
    lda #0
    sta gd_n,x
    lda #1
    sta gd_st,x
    inc gd_clock
    lda gd_clock
    sta gd_age,x
    inx                         ; mark the ground taken
    txa
    ldx gd_p
    sta gd_occ,x
    ldy gd_w
    cpy #2
    bcc :+
    sta gd_occ+1,x
:   jsr g_rand                  ; its colours
    and #1
    sta gd_tmp
    lda gd_kind
    asl a
    ora gd_tmp
    tax
    lda toy_pal,x
    ldy cb_gd
    beq :+
    lda cb_kpal,x               ; (Chord Box has its own colours)
:   sta gd_pl
    ldx gd_p
    jsr gd_setpal
    lda gd_w
    cmp #2
    bcc :+
    ldx gd_p
    inx
    jsr gd_setpal
:   rts

; the oldest grown plant starts to fade
gd_fade_oldest:
    lda #0
    sta gd_tmp                  ; best age gap so far
    ldy #$FF
    ldx #GD_PLANTS-1
@l: lda gd_st,x
    cmp #2
    bne @n
    lda gd_clock
    sec
    sbc gd_age,x
    cmp gd_tmp
    bcc @n
    sta gd_tmp
    txa
    tay
@n: dex
    bpl @l
    tya
    bmi @r
    lda #3
    sta gd_st,y
@r: rts

; X = pair of columns, gd_pl = palette: set its colours (rows 4..23)
gd_setpal:
    lda cb_gd
    beq :+
    jmp cb_setpal
:
    lda gd_pl
    ldy #%11001100              ; keep the other half
    cpx #0
    txa
    and #1
    bne :+
    lda gd_pl                   ; left half: bits 0-1 and 4-5
    sta gd_tmp
    asl a
    asl a
    asl a
    asl a
    ora gd_tmp
    jmp @v
:   ldy #%00110011              ; right half: bits 2-3 and 6-7
    lda gd_pl
    asl a
    asl a
    sta gd_tmp
    asl a
    asl a
    asl a
    asl a
    ora gd_tmp
@v: sta gd_tmp
    sty gd_mask
    txa
    lsr a
    clc
    adc #8                      ; attribute rows 1..5
    sta gd_ai
    lda #5
    sta gd_cnt
@a: ldx gd_ai
    lda gd_attr,x
    and gd_mask
    ora gd_tmp
    sta gd_attr,x
    pha
    txa
    and #31
    tay
    txa
    lsr a
    lsr a
    lsr a
    lsr a
    lsr a
    clc
    adc #30
    tax
    pla
    jsr q_tile
    lda gd_ai
    clc
    adc #8
    sta gd_ai
    dec gd_cnt
    bne @a
    rts

; every few frames: each plant grows (or fades) a tile
gd_tick:
    inc gd_t
    lda gd_t
    and #3
    bne @r
    ldx #GD_PLANTS-1
@l: stx gd_id
    lda gd_st,x
    cmp #1
    beq @grow
    cmp #3
    beq @fade
@n: ldx gd_id
    dex
    bpl @l
@r: rts
@grow:
    ldy gd_n,x
    lda #$FF
    jsr gd_put
    ldx gd_id
    inc gd_n,x
    lda gd_n,x
    ldy gd_kvs,x
    cmp shp_len,y
    bcc @n
    lda #2
    sta gd_st,x
    jmp @n
@fade:
    dec gd_n,x
    ldy gd_n,x
    lda #0
    jsr gd_put
    ldx gd_id
    lda gd_n,x
    bne @n
    sta gd_st,x                 ; gone: free its ground
    ldy gd_x,x
    sta gd_occ,y
    ldy gd_kvs,x
    lda shp_w,y
    cmp #2
    bcc :+
    ldy gd_x,x
    lda #0
    sta gd_occ+1,y
:   lda gd_pend                 ; a plant was waiting for room
    beq @n
    sec
    sbc #1
    ldy #0
    sty gd_pend
    tay
    lda gd_id
    pha
    tya
    jsr gd_plant
    pla
    sta gd_id
    jmp @n

; X = plant, Y = its cell, A = tile ($FF: the shape's own): queue it
gd_put:
    sta gd_tile
    lda cb_gd               ; Chord Box: only on its play screen
    beq :+
    lda menu_on
    ora drum_scr
    beq :+
    rts
:
    sty gd_i2
    ldy gd_kvs,x
    lda gd_x,x
    asl a
    sta gd_col
    lda shp_c_lo,y
    sta ptr
    lda shp_c_hi,y
    sta ptr+1
    lda shp_y_lo,y
    sta ptr2
    lda shp_y_hi,y
    sta ptr2+1
    lda gd_tile
    cmp #$FF
    bne :+
    lda shp_t_lo,y
    sta gd_tp
    lda shp_t_hi,y
    sta gd_tp+1
    ldy gd_i2
    lda (gd_tp),y
    sta gd_tile
:   ldy gd_i2
    lda (ptr),y
    clc
    adc gd_col
    sta gd_col
    lda gd_ground
    sec
    sbc (ptr2),y
    tax
    ldy gd_col
    lda gd_tile
    jmp q_tile

; settings: CLEAR fades everything away
gd_clear_all:
    lda #0
    sta gd_pend
    ldx #GD_PLANTS-1
:   lda gd_st,x
    beq :+
    lda #3
    sta gd_st,x
:   dex
    bpl :--
    rts

; ---------------------------------------------------------------- boot menu
NUM_APPS = 8

launcher:
    lda #1
    sta menu_on             ; (Chord Box's own screen code stays quiet)
    lda #<launch_text
    sta ptr
    lda #>launch_text
    sta ptr+1
    jsr draw_records
    lda #0
    sta app_sel
    jsr l_cursor
    jsr q_flush
    jsr render_on
@loop:
    jsr wait_nmi
    jsr read_pad
    lda pad_new
    and #$08                ; up
    beq :+
    jsr l_clear
    dec app_sel
    bpl @mv
    lda #NUM_APPS-1
    sta app_sel
    jmp @mv
:   lda pad_new
    and #$04                ; down
    beq :+
    jsr l_clear
    inc app_sel
    lda app_sel
    cmp #NUM_APPS
    bcc @mv
    lda #0
    sta app_sel
@mv:
    jsr l_cursor
:   lda pad_new
    and #(BTN_A | BTN_START)
    beq @loop
    jsr render_off          ; go
    jsr clear_nt
    lda #0
    sta gq_n
    lda app_sel
    asl a
    tax
    lda app_entry+1,x
    pha
    lda app_entry,x
    pha
    rts

l_clear:
    lda #0
    jmp l_put
l_cursor:
    lda #'>' - $20
l_put:
    pha
    lda app_sel
    asl a
    clc
    adc #7
    tax
    pla
    ldy #7
    jmp q_tile

; ---------------------------------------------------------------- builders
; One grid screen for four apps. Arp: rows are chord tones. Drums: kick,
; snare, clap, hat, open hat, rim. Bass: chord tones around the bass root.
; Song: the 8 d-pad chords, one column per bar.
arp_builder:
    lda #0
    beq builder
drum_builder:
    lda #1
    bne builder
bass_builder:
    lda #2
    bne builder
song_builder:
    lda #3
builder:
    sta bd_kind
    tax
    lda k_rows,x
    sta bd_rows
    lda k_mono,x
    sta bd_mono
    lda k_steps_lo,x
    sta bd_p
    lda k_steps_hi,x
    sta bd_p+1
    lda #0
    sta bd_slot
    sta bd_cur
    sta bd_row
    sta bd_play
    sta bd_bheld
    sta nm_on
    sta nm_dirty
    sta pg_on
    lda bd_kind
    sta pg_k
    jsr bd_screen
@loop:
    jsr wait_nmi
    jsr read_pad
    lda pg_on
    beq :+
    jsr pg_input
    jmp @eng
:   lda nm_on
    beq :+
    jsr nm_input
    jmp @eng
:   jsr bd_input
@eng:
    jsr engine_frame
    jsr bd_preview
    lda pg_on
    bne :++
    lda nm_on               ; (naming: no icon)
    beq :+
    lda bd_xon
    beq :+
    lda #0
    sta bd_xon
    sta bd_xrow
    sta bd_bheld
:   jsr bd_cross
    jsr bd_redraw
:   jsr nm_draw
    jmp @loop

; draw the builder's screen (rendering is off)
bd_screen:
    lda #0
    sta bd_xon
    sta bd_bheld
    lda #7
    sta bd_xrow
    ldx bd_kind
    lda k_text_lo,x
    sta ptr
    lda k_text_hi,x
    sta ptr+1
    jsr draw_records
    lda #STAT_ROW
    sta nm_row
    lda #2
    sta nm_col
    lda #STAT_ROW+1
    sta nm_hrow
    lda #14
    sta nm_hcol
    lda #$FF
    sta bd_ph
    sta bd_dcur
    sta bd_drow
    lda #$FF                ; draw everything, a column at a time
    sta bd_dirty
    sta bd_dirty+1
    sta bd_stat
@first:
    jsr bd_redraw
    jsr q_flush
    lda bd_dirty
    ora bd_dirty+1
    ora bd_stat
    bne @first
    jmp render_on

; A = length of this slot (fixed 16 for drums and bass)
bd_len:
    jsr bd_lenp
    ldy bd_slot
    lda (ptr2),y
    rts

; ptr2 = this builder's step counts (arps, beats, bass lines, songs)
bd_lenp:
    ldx bd_kind
    lda k_len_lo,x
    sta ptr2
    lda k_len_hi,x
    sta ptr2+1
    rts

; --- input
bd_input:
    lda pad
    and #BTN_B
    beq @bup
    lda bd_bheld
    bne @held
    lda #1                  ; B down: the d-pad icon
    sta bd_bheld
    sta bd_xon
    lda #0
    sta bd_bused
    sta bd_xrow
    jmp @held
@bup:
    lda bd_bheld
    beq @free
    lda #0                  ; B up: the icon goes
    sta bd_bheld
    sta bd_xon
    sta bd_xrow
@free:
    lda pad_new             ; d-pad moves the cursor
    and #$01                ; right
    beq :+
    inc bd_cur
    lda bd_cur
    and #15
    sta bd_cur
:   lda pad_new
    and #$02                ; left
    beq :+
    dec bd_cur
    lda bd_cur
    and #15
    sta bd_cur
:   lda pad_new
    and #$04                ; down
    beq :+
    lda bd_row
    clc
    adc #1
    cmp bd_rows
    bcs :+
    sta bd_row
:   lda pad_new
    and #$08                ; up
    beq :+
    lda bd_row
    beq :+
    dec bd_row
:   jmp @ab
@held:                      ; B held: the grid itself. left/right steps,
    lda pad_new             ; up/down speed (songs: tempo)
    and #BTN_START
    beq :+
    lda #1
    sta bd_bused
    lda bd_kind             ; B + Start: name it
    asl a
    asl a
    asl a
    asl a
    ora bd_slot
    jmp nm_open
:   lda pad_new
    and #$0F
    beq @ab
    sta bd_keys
    lda #1
    sta bd_bused
    lda bd_keys
    and #$01
    beq :+
    lda #1
    jsr bd_steps
:   lda bd_keys
    and #$02
    beq :+
    lda #$FF
    jsr bd_steps
:   lda bd_keys
    and #$08
    beq :+
    lda #1
    jsr bd_speed
:   lda bd_keys
    and #$04
    beq @ab
    lda #$FF
    jsr bd_speed
@ab:
    lda pad_new
    and #BTN_A
    beq :+
    jsr bd_toggle
:   lda pad_new
    and #BTN_SELECT         ; Select: play / stop
    beq :+
    lda bd_play
    eor #1
    jsr bd_set_play
:   lda pad_new
    and #BTN_START          ; Start: settings
    beq :+
    jmp pg_open
:   rts

; A = +1 / -1: number of steps (bars, for songs), 1..16
bd_steps:
    sta bd_tmp
    lda #1
    sta bd_stat
    jsr bd_lenp
    ldy bd_slot
    lda (ptr2),y
    clc
    adc bd_tmp
    beq @r
    cmp #17
    bcs @r
    sta (ptr2),y
    lda #$FF                ; steps past the end are shown blank
    sta bd_dirty
    sta bd_dirty+1
@r: rts

; A = +1 faster / -1 slower (songs: the tempo)
bd_speed:
    sta bd_tmp
    lda #1
    sta bd_stat
    ldx bd_slot
    lda bd_kind
    cmp #3
    bne :+
    lda bd_tmp
    jmp tempo_step
:   cmp #1
    bne @line
    lda ud_spd,x            ; beats: half / same / double
    clc
    adc bd_tmp
    cmp #3
    bcs @r
    sta ud_spd,x
    sta drum_spd
    rts
@line:
    ldy #>ua_spd            ; arps and bass lines: 1/4 .. 1/32
    lda bd_kind
    beq :+
    lda #<ub_spd
    ldy #>ub_spd
    bne :++
:   lda #<ua_spd
:   sta ptr2
    sty ptr2+1
    ldy bd_slot
    lda (ptr2),y
    clc
    adc bd_tmp
    cmp #4
    bcs @r
    sta (ptr2),y
@r: rts

; A = +1 / -1: tempo up or down 1, saved for every app
tempo_step:
    clc
    adc tempo
    cmp #TEMPO_MIN
    bcc @r
    cmp #TEMPO_MAX+1
    bcs @r
@set:
    sta tempo
    sta sv_tempo
    jmp set_tinc
@r: rts

bd_set_slot:
    sta bd_slot
    lda #$FF
    sta bd_dirty
    sta bd_dirty+1
    sta bd_stat
    lda bd_play
    beq :+
    jmp bd_sound            ; playing: switch to it
:   rts

; Y = this cell's index (slot*16 + step)
bd_index:
    lda bd_slot
    asl a
    asl a
    asl a
    asl a
    ora bd_cur
    tay
    rts

bd_toggle:
    jsr bd_index
    lda bd_mono
    beq @hits
    lda bd_rows             ; the value of this row (top row = highest)
    sec
    sbc bd_row
    cmp (bd_p),y
    bne :+
    lda #0                  ; the same again: clear it
:   sta (bd_p),y
    jmp bd_dirty_cur
@hits:
    ldx bd_row
    lda (bd_p),y
    eor drow_bit,x
    sta (bd_p),y
    jmp bd_dirty_cur

bd_clear_step:
    jsr bd_index
    lda #0
    sta (bd_p),y
bd_dirty_cur:
    ldx bd_cur
bd_dirty_x:
    lda bitmask16_lo,x
    ora bd_dirty
    sta bd_dirty
    lda bitmask16_hi,x
    ora bd_dirty+1
    sta bd_dirty+1
    rts

; --- preview
bd_set_play:
    sta bd_play
    lda #1
    sta bd_stat
    lda bd_play
    bne bd_sound
    lda #0                  ; stop everything
    sta bass_sel
    jsr song_set
    jsr chord_off
    lda #0
    jmp drum_set

; start (or switch) the sound for this slot
bd_sound:
    lda #1                  ; (previews' beats at their own speed)
    sta drum_spd
    ldx bd_kind
    lda #0
    sta bd_bar
    sta bd_chord
    lda beat_pos
    sta bd_lastbp
    cpx #1
    beq @drum
    cpx #3
    beq @song
    cpx #2
    beq @bass
    lda #ST_USER            ; arp
    clc
    adc bd_slot
    sta style
    lda #1                  ; the I chord
    jmp apply_dir
@bass:
    lda bd_slot
    clc
    adc #1
    sta bass_sel
    lda #ST_CHORD           ; plain chords over it, and a beat
    sta style
    lda #1
    jsr bd_beat
    lda #1
    jmp apply_dir
@song:
    lda #ST_UP
    sta style
    lda #1
    jsr bd_beat
    lda bd_slot
    clc
    adc #1
    jmp song_set
@drum:
    ldx bd_slot             ; at this beat's speed
    lda ud_spd,x
    sta drum_spd
    lda #NUM_BUILTIN_DRUMS
    clc
    adc bd_slot
bd_beat:
    ldx drum_pat
    sta drum_pat
    cpx #0
    bne :+
    jmp drum_sync
:   rts

; arp and bass previews walk I - vi - IV - V, two bars each
bd_preview:
    lda bd_play
    beq @r
    lda bd_kind
    beq :+
    cmp #2
    bne @r
:   lda beat_pos
    cmp bd_lastbp
    sta bd_lastbp
    bcs @r                  ; no new bar
    inc bd_bar
    lda bd_bar
    cmp #2
    bcc @r
    lda #0
    sta bd_bar
    lda bd_chord
    clc
    adc #1
    and #3
    sta bd_chord
    tax
    lda prog_dirs,x
    jmp apply_dir
@r: rts

; --- screen: columns, cursor, playhead, status (a few each frame)
bd_redraw:
    ldy #2                  ; up to 2 grid columns a frame
@col:
    lda bd_dirty
    ora bd_dirty+1
    beq @cursor
    ldx #0                  ; lowest dirty step
:   lda bitmask16_lo,x
    and bd_dirty
    bne :+
    lda bitmask16_hi,x
    and bd_dirty+1
    bne :+
    inx
    bne :-
:   lda bitmask16_lo,x
    eor #$FF
    and bd_dirty
    sta bd_dirty
    lda bitmask16_hi,x
    eor #$FF
    and bd_dirty+1
    sta bd_dirty+1
    sty bd_cnt
    jsr bd_draw_col
    ldy bd_cnt
    dey
    bne @col
@cursor:
    lda bd_cur              ; the cursor moved: redraw both columns
    cmp bd_dcur
    bne :+
    lda bd_row
    cmp bd_drow
    beq @ph
:   ldx bd_dcur
    bmi :+
    jsr bd_dirty_x
:   ldx bd_cur
    stx bd_dcur
    lda bd_row
    sta bd_drow
    jsr bd_dirty_x
@ph:
    jsr bd_playstep         ; A = step playing, or $FF
    cmp bd_ph
    beq @stat
    pha
    ldx bd_ph
    bmi :+
    lda step_col,x
    tay
    ldx #PH_ROW
    lda #0
    jsr q_tile
:   pla
    sta bd_ph
    tax
    bmi @stat
    lda step_col,x
    tay
    ldx #PH_ROW
    lda #'v' - $20
    jsr q_tile
@stat:
    lda bd_stat
    beq @r
    lda gq_n                ; (wait for a quiet frame)
    cmp #GQ_SIZE-30
    bcs @r
    lda nm_on               ; (not while it is being named)
    bne @r
    lda #0
    sta bd_stat
    lda bd_kind             ; this slot's name
    asl a
    asl a
    asl a
    asl a
    ora bd_slot
    jsr nm_show
    jsr bd_len              ; steps / bars
    jsr q_num3
    ldx #SPD_ROW
    ldy #8
    jsr q_str
    jsr bd_speed_text       ; speed / tempo
    ldx #SPD_ROW
    ldy #19
    jsr q_str
    lda #<s_stopped
    ldx #>s_stopped
    ldy bd_play
    beq :+
    lda #<s_playing
    ldx #>s_playing
:   sta ptr
    stx ptr+1
    ldx #STAT_ROW
    ldy #23
    jsr q_str
@r: rts

; hold B: a small d-pad under the grid, a row a frame (or rubbed out)
CX_ROW = 18
CX_COL = 5
CX_W   = 22
bd_cross:
    lda bd_xrow
    cmp #7
    bcs @r
    lda gq_n                ; (a quiet frame)
    bne @r
    ldx bd_xrow
    lda bx_off,x
    sta bd_cnt
    lda #0
    sta bd_tmp
@c: lda #0
    ldy bd_xon
    beq :+
    ldy bd_cnt
    lda bx_tab,y
:   ldy bd_tmp
    pha
    tya
    clc
    adc #CX_COL
    tay
    lda bd_xrow
    clc
    adc #CX_ROW
    tax
    pla
    jsr q_tile
    inc bd_cnt
    inc bd_tmp
    lda bd_tmp
    cmp #CX_W
    bne @c
    lda bd_xon              ; the middle: what left / right changes
    beq @n
    lda bd_xrow
    cmp #3
    bne @n
    lda #<bx_steps
    ldx #>bx_steps
    ldy bd_kind
    cpy #3
    bne :+
    lda #<bx_bars
    ldx #>bx_bars
:   sta ptr
    stx ptr+1
    ldx #CX_ROW+3
    ldy #CX_COL+8
    jsr q_str
@n: inc bd_xrow
@r: rts

; ptr = this slot's speed as text (songs: the tempo), padded to 6
bd_speed_text:
    ldx bd_slot
    lda bd_kind
    cmp #3
    bne :+
    lda tempo
    jmp q_num3              ; (leaves ptr at the number)
:   cmp #1
    bne :+
    ldy ud_spd,x
    lda dspd_t_lo,y
    sta ptr
    lda dspd_t_hi,y
    sta ptr+1
    rts
:   cmp #2
    beq :+
    ldy ua_spd,x
    jmp :++
:   ldy ub_spd,x
:   lda spd_t_lo,y
    sta ptr
    lda spd_t_hi,y
    sta ptr+1
    rts

; A = the step playing now, or $FF
bd_playstep:
    lda bd_play
    beq @none
    ldx bd_kind
    beq @arp
    dex
    beq @drum
    dex
    beq @bass
    lda song_bar
    rts
@bass:
    lda b_step
    rts
@arp:
    lda gate
    beq @none
    ldx bd_slot
    lda stepi
    bne :+
    lda ua_len,x
:   sec
    sbc #1
    rts
@drum:
    lda drum_step
    sec
    sbc #1
    and #15
    rts
@none:
    lda #$FF
    rts

; queue the cells of step X
bd_draw_col:
    stx bd_tmp
    lda step_col,x
    sta bd_col
    jsr bd_len
    sta tmp4
    lda bd_slot
    asl a
    asl a
    asl a
    asl a
    ora bd_tmp
    tay
    lda (bd_p),y
    sta tmp3                ; this step's value
    lda bd_tmp
    cmp tmp4
    bcc :+
    lda #$FF                ; past the end: blank
    sta tmp3
:   ldx #0
@cell:
    lda tmp3
    cmp #$FF
    beq @blank
    lda bd_mono
    beq @hit
    stx tmp4                ; one note: is it this row's?
    lda bd_rows
    sec
    sbc tmp4
    cmp tmp3
    beq @on
    bne @off
@hit:
    lda tmp3
    and drow_bit,x
    bne @on
@off:
    lda #T_OFF
    bne @put
@on:
    lda #T_ON
    bne @put
@blank:
    lda #0
@put:
    jsr bd_curtile
    stx tmp4
    pha
    txa
    clc
    adc #GRID_ROW
    tax
    ldy bd_col
    pla
    jsr q_tile
    ldx tmp4
    inx
    cpx bd_rows
    bne @cell
    rts

; A = cell tile for row X of step bd_tmp: the cursor's cell is outlined
bd_curtile:
    cpx bd_row
    bne @r
    ldy bd_tmp
    cpy bd_cur
    bne @r
    cmp #T_ON
    beq :+
    lda #G_CUR_OFF
    rts
:   lda #G_CUR_ON
@r: rts

; EXIT, from any app's settings: back to the app menu. Everything you
; made is already in the save; a fresh start is the cleanest way back.
exit_app:
    lda #0
    sta PPUMASK
    sta PPUCTRL
    sta $4015               ; (quiet)
    jmp reset

; ---------------------------------------------------------------- settings page
; Start in a builder or the sound designer: a page like Chord Box's
; settings. Up/down picks a line, left/right changes it, A acts on it
; (PLAY, NAME, EXIT), Start goes back. The music keeps going.
PG_ROW = 8                  ; first line on screen (then every other row)
PG_VAL = 16                 ; value column
P_PLAY = 0
P_SLOT = 1
P_LEN  = 2
P_NAME = 3
P_EXIT = 4
P_CLEAR = 5
P_SPEED = 6
P_TEMPO = 7

; X = line: A = what it is (P_...)
pg_id:
    txa
    ldy pg_k
    clc
    adc pg_off,y
    tay
    lda pg_ids,y
    rts

; A = lines on this page
pg_count:
    ldy pg_k
    lda pg_cnt,y
    rts

; X = line: X = its screen row
pg_rowx:
    txa
    asl a
    clc
    adc #PG_ROW
    tax
    rts

pg_open:
    lda #1
    sta pg_on
    lda #0
    sta pg_sel
    lda #$FF
    sta pg_dsel
    jsr render_off
    jsr clear_nt
    lda #0
    sta gq_n
    lda #<pg_text
    sta ptr
    lda #>pg_text
    sta ptr+1
    jsr draw_records
    ldx #0                      ; the labels
@lab:
    stx pg_dsel
    jsr pg_id
    tay
    lda pg_lab_lo,y
    sta ptr
    lda pg_lab_hi,y
    sta ptr+1
    cpy #P_SLOT
    bne :+
    ldy pg_k
    lda pg_slot_lo,y
    sta ptr
    lda pg_slot_hi,y
    sta ptr+1
:   cpy #P_LEN
    bne :+
    ldy pg_k
    lda pg_len_lo,y
    sta ptr
    lda pg_len_hi,y
    sta ptr+1
:   ldx pg_dsel
    jsr pg_rowx
    ldy #4
    jsr q_str
    jsr q_flush
    ldx pg_dsel
    inx
    jsr pg_count
    sta tmp2
    cpx tmp2
    bne @lab
    ldx #0                      ; the name line: where the editor works
:   jsr pg_id
    cmp #P_NAME
    beq :+
    inx
    cpx #7
    bne :-
:   jsr pg_rowx
    stx nm_row
    lda #PG_VAL
    sta nm_col
    lda #24
    sta nm_hrow
    lda #4
    sta nm_hcol
    lda #$FF
    sta pg_dsel
    jsr pg_vals
    jsr q_flush
    jsr pg_cursor
    jsr q_flush
    jmp render_on

pg_close:
    lda #0
    sta pg_on
    jsr render_off
    jsr clear_nt
    lda #0
    sta gq_n
    lda pg_k
    cmp #5
    bcc :+
    jmp gd_screen
:   cmp #4
    bcc :+
    jmp sd_screen
:   lda #$FF                    ; (the status line redraws too)
    sta bd_stat
    jmp bd_screen

pg_input:
    lda nm_on
    beq :+
    jmp nm_input
:   lda pad_new
    and #BTN_START
    beq :+
    jmp pg_close
:   jsr pg_count
    sta tmp2
    lda pad_new
    and #$08                    ; up
    beq :+
    dec pg_sel
    bpl :+
    ldx tmp2
    dex
    stx pg_sel
:   lda pad_new
    and #$04                    ; down
    beq :+
    inc pg_sel
    lda pg_sel
    cmp tmp2
    bcc :+
    lda #0
    sta pg_sel
:   jsr pg_cursor
    lda pad_new
    and #$01
    beq :+
    lda #1
    jmp pg_change
:   lda pad_new
    and #$02
    beq :+
    lda #$FF
    jmp pg_change
:   lda pad_new
    and #BTN_A
    beq @r
    ldx pg_sel
    jsr pg_id
    cmp #P_NAME
    bne :+
    lda pg_k                    ; A on NAME: the editor
    asl a
    asl a
    asl a
    asl a
    ora bd_slot
    jmp nm_open
:   cmp #P_EXIT
    bne :+
    jmp exit_app
:   cmp #P_CLEAR
    bne :+
    jsr gd_clear_all            ; clear the garden, and back to it
    jmp pg_close
:   cmp #P_LEN
    beq @r
    lda #1                      ; PLAY, SLOT: like right
    jmp pg_change
@r: rts

; A = +1 / -1 on the line the cursor is on
pg_change:
    sta tmp4
    ldx pg_sel
    jsr pg_id
    cmp #P_PLAY
    bne @slot
    lda pg_k
    cmp #4
    bcc :+
    jsr sd_play_toggle
    jmp pg_vals
:   lda bd_play
    eor #1
    jsr bd_set_play
    jmp pg_vals
@slot:
    cmp #P_SLOT
    bne @len
    lda bd_slot
    clc
    adc tmp4
    and #NUM_SLOTS-1
    ldx pg_k
    cpx #4
    bcc :+
    sta bd_slot
    clc
    adc #NUM_BUILTIN_PATCHES
    sta patch
    jmp pg_vals
:   jsr bd_set_slot
    jmp pg_vals
@len:
    cmp #P_LEN
    bne @spd
    lda tmp4
    jsr bd_steps
    jmp pg_vals
@spd:
    cmp #P_SPEED
    bne @tmp
    lda tmp4
    jsr bd_speed
    jmp pg_vals
@tmp:
    cmp #P_TEMPO
    bne @r
    lda tmp4
    jsr tempo_step
    jmp pg_vals
@r: rts

; the values of every line
pg_vals:
    ldx #0
@v: stx pg_dsel+0               ; (pg_dsel is redrawn below anyway)
    stx tmp3
    jsr pg_id
    sta tmp2
    ldx tmp3
    jsr pg_rowx
    stx tmp3                    ; tmp3 = screen row now
    lda tmp2
    cmp #P_PLAY
    bne :+
    lda #<s_off3
    ldx #>s_off3
    ldy bd_play
    beq @str
    lda #<s_on3
    ldx #>s_on3
    bne @str
:   cmp #P_SLOT
    bne :+
    ldx bd_slot
    inx
    txa
    jmp @num
:   cmp #P_LEN
    bne :+
    jsr bd_len
    jmp @num
:   cmp #P_TEMPO
    bne :+
    lda tempo
    jmp @num
:   cmp #P_SPEED
    bne :+
    jsr bd_speed_text
    ldx tmp3
    ldy #PG_VAL
    jsr q_str
    jmp @next
:   cmp #P_NAME
    bne :+
    lda pg_k
    asl a
    asl a
    asl a
    asl a
    ora bd_slot
    jsr nm_show
    jmp @next
:   cmp #P_CLEAR
    bne :+
    lda #<s_a_hint
    ldx #>s_a_hint
    bne @str
:   lda #<s_exit_hint
    ldx #>s_exit_hint
@str:
    sta ptr
    stx ptr+1
    ldx tmp3
    ldy #PG_VAL
    jsr q_str
    jmp @next
@num:
    jsr q_num3
    ldx tmp3
    ldy #PG_VAL
    jsr q_str
@next:
    ldx pg_dsel+0
    inx
    jsr pg_count
    sta tmp2
    cpx tmp2
    beq :+
    jmp @v
:   lda #$FF
    sta pg_dsel
    rts

; ">" beside the line
pg_cursor:
    lda pg_sel
    cmp pg_dsel
    beq @r
    ldx pg_dsel
    bmi :+
    jsr pg_rowx
    ldy #2
    lda #0
    jsr q_tile
:   ldx pg_sel
    stx pg_dsel
    jsr pg_rowx
    ldy #2
    lda #'>' - $20
    jmp q_tile
@r: rts

; ---------------------------------------------------------------- names
; Every arp, beat, bass, song and sound has a name of up to 10 letters,
; kept in the save. Chord Box lists them by name. B + Start opens the
; editor: left/right moves, up/down picks the letter, A next letter,
; B a space, Start done.

; ptr = name A (kind*4 + slot) in the save
nm_ptr:
    tax
    lda nm_lo,x
    sta ptr
    lda nm_hi,x
    sta ptr+1
    rts

; queue name A at nm_row/nm_col, padded to 10 with spaces
nm_show:
    jsr nm_ptr
    ldy #0
:   lda (ptr),y
    beq @pad
    sec
    sbc #$20
    jsr @put
    iny
    cpy #NM_LEN
    bne :-
    rts
@pad:
    lda #0
    jsr @put
    iny
    cpy #NM_LEN
    bne @pad
    rts
@put:
    sty tmp4
    pha
    tya
    clc
    adc nm_col
    tay
    ldx nm_row
    pla
    jsr q_tile
    ldy tmp4
    rts

; A = name index: open the editor on it
nm_open:
    sta nm_idx
    jsr nm_ptr
    ldy #0                  ; copy it in, padded with spaces
    ldx #0
:   lda (ptr),y
    beq @sp
    sta nm_buf,y
    iny
    cpy #NM_LEN
    bne :-
    beq @done
@sp:
    lda #' '
:   sta nm_buf,y
    iny
    cpy #NM_LEN
    bne :-
@done:
    lda #0
    sta nm_cur
    lda #1
    sta nm_on
    lda #3
    sta nm_dirty
    rts

nm_input:
    lda pad_new
    and #BTN_START          ; Start: done
    beq :+
    lda #0
    sta nm_on
    lda #5
    sta nm_dirty
    lda #$FF
    sta bd_stat
    rts
:   lda pad_new
    and #$01                ; right, or A: next letter
    bne @next
    lda pad_new
    and #BTN_A
    beq :+
@next:
    lda nm_cur
    cmp #NM_LEN-1
    bcs :+
    inc nm_cur
    lda #2
    ora nm_dirty
    sta nm_dirty
:   lda pad_new
    and #$02                ; left
    beq :+
    lda nm_cur
    beq :+
    dec nm_cur
    lda #2
    ora nm_dirty
    sta nm_dirty
:   lda pad_new
    and #BTN_B              ; B: a space
    beq :+
    lda #' '
    jmp nm_set
:   lda pad_new
    and #$08                ; up: next letter in the list
    beq :+
    jsr nm_find
    inx
    cpx #NM_NCH
    bcc @ok
    ldx #0
@ok:
    lda nm_chars,x
    jmp nm_set
:   lda pad_new
    and #$04                ; down: the one before
    beq @r
    jsr nm_find
    dex
    bpl :+
    ldx #NM_NCH-1
:   lda nm_chars,x
    jmp nm_set
@r: rts

; X = where the letter under the cursor is in the list (0 if not there)
nm_find:
    ldy nm_cur
    lda nm_buf,y
    ldx #NM_NCH-1
:   cmp nm_chars,x
    beq @r
    dex
    bne :-
@r: rts

; A = the letter under the cursor; save the name straight away
nm_set:
    ldy nm_cur
    sta nm_buf,y
    lda nm_idx
    jsr nm_ptr
    ldy #0
:   lda nm_buf,y
    sta (ptr),y
    iny
    cpy #NM_LEN
    bne :-
    lda #0
    sta (ptr),y
@trim:                      ; trailing spaces end the name
    dey
    bmi @blank
    lda (ptr),y
    cmp #' '
    bne @ok
    lda #0
    sta (ptr),y
    beq @trim
@blank:                     ; all spaces: keep a dash so it shows
    ldy #0
    lda #'-'
    sta (ptr),y
@ok:
    lda #1
    ora nm_dirty
    sta nm_dirty
    rts

; redraw what the editor changed: 1 name, 2 cursor + hint, 4 hint off
nm_draw:
    lda nm_dirty
    beq @r
    lda gq_n
    cmp #GQ_SIZE-32
    bcs @r
    lda nm_dirty
    and #1
    beq :+
    lda nm_idx
    jsr nm_show
:   lda nm_dirty
    and #6
    beq @done
    ldx #0                  ; the caret line under the name
@c: lda #0
    ldy nm_on
    beq :+
    cpx nm_cur
    bne :+
    lda #'^' - $20
:   stx bd_tmp
    pha
    txa
    clc
    adc nm_col
    tay
    ldx nm_row
    inx
    pla
    jsr q_tile
    ldx bd_tmp
    inx
    cpx #NM_LEN
    bne @c
    lda #<s_nm_hint
    ldx #>s_nm_hint
    ldy nm_on
    bne :+
    lda #<s_nm_clear
    ldx #>s_nm_clear
:   sta ptr
    stx ptr+1
    ldy nm_hcol
    ldx nm_hrow
    jsr q_str
@done:
    lda #0
    sta nm_dirty
@r: rts

; ---------------------------------------------------------------- sound designer
; Make MY SOUND 1-4: up/down picks a line, left/right changes it, Start
; plays an arp with it, B + left/right picks the sound.
SD_LINES = 11
SD_ROW   = 6

sound_designer:
    lda #0
    sta bd_slot
    sta sd_line
    sta bd_play
    sta bd_bheld
    sta nm_on
    sta nm_dirty
    sta pg_on
    lda #4
    sta pg_k
    lda #NUM_BUILTIN_PATCHES
    sta patch
    lda #ST_UP
    sta style
    jsr sd_screen
@loop:
    jsr wait_nmi
    jsr read_pad
    lda pg_on
    beq :+
    jsr pg_input
    jmp @eng
:   lda nm_on
    beq :+
    jsr nm_input
    jmp @eng
:   jsr sd_input
@eng:
    jsr engine_frame
    jsr bd_preview_sd
    lda pg_on
    bne :+
    jsr sd_cursor
:   jsr nm_draw
    jmp @loop

; draw the sound designer's screen (rendering is off)
sd_screen:
    lda #<sd_text
    sta ptr
    lda #>sd_text
    sta ptr+1
    jsr draw_records
    lda #4
    sta nm_row
    sta nm_col
    lda #5
    sta nm_hrow
    lda #16
    sta nm_hcol
    lda #$FF
    sta sd_dline
    jsr sd_draw_all
    jsr q_flush
    jsr sd_cursor
    jsr q_flush
    jmp render_on

sd_input:
    lda #0                  ; (no B shortcuts here: the sound is picked in
    sta bd_bheld            ; the settings)
    lda pad_new
    and #BTN_SELECT         ; Select: play / stop
    beq :+
    jsr sd_play_toggle
:   lda pad_new
    and #BTN_START          ; Start: settings
    beq :+
    jmp pg_open
:   jmp sd_input_rest

; play / stop the arp with this sound
sd_play_toggle:
    lda bd_play
    eor #1
    sta bd_play
    beq @stop
    lda #0
    sta bd_bar
    sta bd_chord
    lda beat_pos
    sta bd_lastbp
    lda #1
    jmp apply_dir
@stop:
    jmp chord_off

sd_input_rest:
    lda pad_new
    and #BTN_A                  ; A: play / stop a chord too
    beq :+
    lda gate
    beq @on
    jsr chord_off
    jmp :+
@on:
    lda #1
    jsr apply_dir
:   lda bd_bheld
    beq @free
    lda pad_new                 ; B + left/right: which sound
    and #$01
    beq :+
    lda bd_slot
    clc
    adc #1
    jmp @slot
:   lda pad_new
    and #$02
    beq @r
    lda bd_slot
    sec
    sbc #1
@slot:
    and #NUM_SLOTS-1
    sta bd_slot
    lda #1
    sta bd_bused
    lda bd_slot
    clc
    adc #NUM_BUILTIN_PATCHES
    sta patch
    jmp sd_draw_vals
@free:
    lda pad_new
    and #$08                    ; up
    beq :+
    lda sd_line
    beq :+
    dec sd_line
:   lda pad_new
    and #$04                    ; down
    beq :+
    lda sd_line
    cmp #SD_LINES-1
    bcs :+
    inc sd_line
:   lda pad_new
    and #$01
    beq :+
    lda #1
    jmp sd_change
:   lda pad_new
    and #$02
    beq @r
    lda #$FF
    jmp sd_change
@r: rts

; A = +1 / -1 on line sd_line of sound bd_slot
sd_change:
    sta tmp4
    ldx bd_slot
    lda sd_line
    bne @not_duty
    lda up_duty,x
    clc
    adc #$40
    bit tmp4
    bpl :+
    sec
    sbc #$80
:   sta up_duty,x
    jmp @done
@not_duty:
    cmp #4
    bcs @fx
    tay                         ; 1 volume 1-15, 2 sustain 0-15, 3 decay 1-15
    lda sd_ptr_lo-1,y
    sta ptr2
    lda sd_ptr_hi-1,y
    sta ptr2+1
    lda sd_lo-1,y
    sta tmp2
    lda sd_hi-1,y
    sta tmp3
    txa
    tay
    lda (ptr2),y
    clc
    adc tmp4
    cmp tmp2
    bcc @r
    cmp tmp3
    beq :+
    bcs @r
:   sta (ptr2),y
    jmp @done
@fx:
    sec                         ; lines 4-10: effects on / off
    sbc #4
    tay
    lda up_fx,x
    eor sd_fxbit,y
    sta up_fx,x
@done:
    ldx bd_slot
    jsr sd_load
    jmp sd_draw_vals
@r: rts

; ">" beside the line
sd_cursor:
    lda sd_line
    cmp sd_dline
    beq @r
    lda sd_dline
    bmi :+
    asl a
    clc
    adc #SD_ROW
    tax
    ldy #2
    lda #0
    jsr q_tile
:   lda sd_line
    sta sd_dline
    asl a
    clc
    adc #SD_ROW
    tax
    ldy #2
    lda #'>' - $20
    jmp q_tile
@r: rts

; rendering off: labels are static (sd_text); values via the queue
sd_draw_all:
sd_draw_vals:
    lda bd_slot                 ; its name, and its number
    ora #64
    jsr nm_show
    ldx bd_slot
    inx
    txa
    jsr q_num3
    ldx #4
    ldy #17
    jsr q_str
    ldx bd_slot
    lda up_duty,x               ; duty
    rol a
    rol a
    rol a
    and #3
    tax
    lda duty_lo,x
    sta ptr
    lda duty_hi,x
    sta ptr+1
    ldx #SD_ROW
    ldy #18
    jsr q_str
    ldx bd_slot
    lda up_peak,x
    jsr q_num3
    ldx #SD_ROW+2
    ldy #17
    jsr q_str
    ldx bd_slot
    lda up_sust,x
    jsr q_num3
    ldx #SD_ROW+4
    ldy #17
    jsr q_str
    ldx bd_slot
    lda up_rate,x
    jsr q_num3
    ldx #SD_ROW+6
    ldy #17
    jsr q_str
    lda #0                      ; effects
    sta sd_tmpi
@fx:
    ldx bd_slot
    ldy sd_tmpi
    lda up_fx,x
    and sd_fxbit,y
    beq :+
    lda #<s_on3
    ldx #>s_on3
    bne :++
:   lda #<s_off3
    ldx #>s_off3
:   sta ptr
    stx ptr+1
    lda sd_tmpi
    asl a
    clc
    adc #SD_ROW+8
    tax
    ldy #18
    jsr q_str
    inc sd_tmpi
    lda sd_tmpi
    cmp #7
    bne @fx
    rts

; preview: I - vi - IV - V while playing
bd_preview_sd:
    lda bd_play
    beq @r
    lda #0
    sta bd_kind
    jmp bd_preview
@r: rts

; ---------------------------------------------------------------- metronome
; Up/down tempo, left/right beats in the bar, A click on/off,
; B + left/right reference tone, Start tone on/off.
metronome:
    lda #<mt_text
    sta ptr
    lda #>mt_text
    sta ptr+1
    jsr draw_records
    lda #4
    sta mt_beats
    lda #69                     ; A4 = 440 Hz
    sta mt_tone
    lda #1
    sta mt_click
    lda #0
    sta mt_toneon
    sta mt_beat
    sta mt_t
    lda #$FF
    sta mt_dbeat
    sta mt_dsel
    lda #0
    sta mt_sel
    jsr mt_vals
    jsr q_flush
    jsr mt_cursor
    jsr q_flush
    jsr render_on
@loop:
    jsr wait_nmi
    jsr read_pad
    jsr mt_input
    jsr engine_frame
    jsr mt_show
    jmp @loop

mt_input:
    lda pad_new
    and #(BTN_START | BTN_SELECT) ; Select (or Start): the tone on / off
    beq :+
    lda #4
    sta mt_sel
    jsr mt_cursor
    lda #1
    jmp mt_change
:   lda pad_new
    and #$08                    ; up / down: the line
    beq :+
    dec mt_sel
    bpl :+
    lda #MT_LINES-1
    sta mt_sel
:   lda pad_new
    and #$04
    beq :+
    inc mt_sel
    lda mt_sel
    cmp #MT_LINES
    bcc :+
    lda #0
    sta mt_sel
:   jsr mt_cursor
    lda pad_new
    and #$01
    beq :+
    lda #1
    jmp mt_change
:   lda pad_new
    and #$02
    beq :+
    lda #$FF
    jmp mt_change
:   lda pad_new
    and #BTN_A
    beq @r
    lda mt_sel
    cmp #MT_LINES-1
    bne :+
    jmp exit_app                ; A on EXIT
:   cmp #2
    beq :+
    cmp #4
    bne @r
:   lda #1
    jmp mt_change
@r: rts

; A = +1 / -1 on line mt_sel
mt_change:
    sta tmp4
    ldx mt_sel
    bne @beats
    jmp mt_tempo
@beats:
    dex
    bne @click
    clc
    adc mt_beats
    beq @r
    cmp #9
    bcs @r
    sta mt_beats
    jmp mt_vals
@click:
    dex
    bne @tone
    lda mt_click
    eor #1
    sta mt_click
    jmp mt_vals
@tone:
    dex
    bne @on
    clc
    adc mt_tone
    cmp #41
    bcc @r
    cmp #85
    bcs @r
    sta mt_tone
    jsr mt_tone_out
    jmp mt_vals
@on:
    dex
    bne @r
    lda mt_toneon
    eor #1
    sta mt_toneon
    jsr mt_tone_out
    jmp mt_vals
@r: rts

; ">" beside the line
mt_cursor:
    lda mt_sel
    cmp mt_dsel
    beq @r
    lda mt_dsel
    bmi :+
    asl a
    adc #13
    tax
    ldy #2
    lda #0
    jsr q_tile
:   lda mt_sel
    sta mt_dsel
    asl a
    adc #13
    tax
    ldy #2
    lda #'>' - $20
    jmp q_tile
@r: rts

; A = +1 / -1 BPM (saved for every app)
mt_tempo:
    clc
    adc tempo
    cmp #TEMPO_MIN
    bcc @r
    cmp #TEMPO_MAX+1
    bcs @r
    sta tempo
    sta sv_tempo
    jsr set_tinc
    jmp mt_vals
@r: rts

mt_tone_out:
    lda mt_toneon
    bne :+
    jmp tri_off
:   lda mt_tone
    jmp tri_on

; the click: a beat every 48 ticks of the music clock
mt_show:
    lda beat_pos
    ldx #0
:   cmp #48
    bcc :+
    sbc #48
    inx
    bne :-
:   cpx mt_t                    ; a new beat
    beq @r
    stx mt_t
    lda mt_beat
    sta tmp2
    inc mt_beat
    lda mt_beat
    cmp mt_beats
    bcc :+
    lda #0
    sta mt_beat
:   lda mt_click
    beq @dots
    lda tmp2
    bne @tick
    ldx #0                      ; the 1: kick + open hat
    jsr dmc_play
    ldx #3
    jsr noise_start
    jmp @dots
@tick:
    ldx #4
    jsr noise_start
@dots:
    ldx #0                      ; beat lights
@dl:
    lda #0
    cpx mt_beats
    bcs @put
    lda #G_CELL_OFF
    cpx tmp2
    bne @put
    lda #G_CELL_ON
@put:
    stx tmp3
    pha
    txa
    asl a
    asl a
    clc
    adc #3
    tay
    ldx #9
    pla
    jsr q_tile
    ldx tmp3
    inx
    cpx #8
    bne @dl
@r: rts

mt_vals:
    lda tempo
    jsr q_num3
    ldx #13
    ldy #14
    jsr q_str
    lda mt_beats
    clc
    adc #'0' - $20
    ldx #15
    ldy #16
    jsr q_tile
    lda #<s_off3
    ldx #>s_off3
    ldy mt_click
    beq :+
    lda #<s_on3
    ldx #>s_on3
:   sta ptr
    stx ptr+1
    ldx #17
    ldy #14
    jsr q_str
    lda mt_tone                 ; note name + octave
    sta tmp
    ldx #0
:   lda tmp
    cmp #12
    bcc :+
    sbc #12
    sta tmp
    inx
    bne :-
:   stx tmp2
    pha
    jsr sb_reset
    lda #0
    sta spellflat
    pla
    jsr sb_note
    lda tmp2
    clc
    adc #'0' - 1
    jsr sb_char
    lda #' '
    jsr sb_char
    lda #' '
    jsr sb_char
    lda #0
    ldy sblen
    sta sb,y
    lda #<sb
    sta ptr
    lda #>sb
    sta ptr+1
    ldx #19
    ldy #14
    jsr q_str
    lda #<s_off3
    ldx #>s_off3
    ldy mt_toneon
    beq :+
    lda #<s_on3
    ldx #>s_on3
:   sta ptr
    stx ptr+1
    ldx #21
    ldy #14
    jmp q_str

; ---------------------------------------------------------------- data
sv_tag:     .byte "CBX5"
; starters for the first four of each (the old save layout, in order)
def_ua_len: .byte 8, 8, 16, 16
def_ua:
    ; arp 1: up and back over the octave
    .byte 1,2,3,4,3,2,4,3, 0,0,0,0,0,0,0,0
    ; arp 2: broken chord
    .byte 1,3,2,3,4,3,2,3, 0,0,0,0,0,0,0,0
    ; arp 3: with rests
    .byte 1,0,2,0,3,4,0,3, 2,0,1,0,6,0,5,0
    ; arp 4: two octaves up and down
    .byte 1,2,3,4,5,6,5,4, 3,2,1,2,3,4,5,6
def_ud:
    ; beat 1: rock
    .byte 1|4,0,4,0, 2|4,0,4,0, 1|4,0,1|4,0, 2|4,0,4,4
    ; beat 2: four on the floor, clap, open hats
    .byte 1,0,8,0, 1|32,0,8,0, 1,0,8,0, 1|32,0,8,4
    ; beat 3: a start
    .byte 1,0,0,0, 0,0,0,0, 2,0,0,0, 0,0,0,0
    ; beat 4: empty
    .byte 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0
def_ub:
    ; bass 1: root pulse with the 5th
    .byte 3,0,0,3, 0,0,5,0, 3,0,0,3, 0,0,5,0
    ; bass 2: octaves
    .byte 1,0,3,0, 1,0,3,0, 1,0,3,0, 1,0,3,0
    ; bass 3: walking
    .byte 3,0,4,0, 5,0,6,0, 5,0,4,0, 3,0,2,0
    ; bass 4: dembow
    .byte 1,0,0,1, 0,0,3,0, 1,0,0,1, 0,0,2,0
def_us_len: .byte 4, 4, 8, 8
def_us:
    .byte 1,5,6,4, 0,0,0,0, 0,0,0,0, 0,0,0,0     ; I V vi IV
    .byte 6,4,1,5, 0,0,0,0, 0,0,0,0, 0,0,0,0     ; vi IV I V
    .byte 1,6,4,5, 1,6,2,5, 0,0,0,0, 0,0,0,0     ; I vi IV V I vi ii V
    .byte 1,3,6,4, 2,5,1,8, 0,0,0,0, 0,0,0,0
    ; my sounds start as soft, pluck, chorus, dream
def_up:
    .byte $80, $40, $40, $80                    ; duty
    .byte 9, 12, 10, 8                          ; volume
    .byte 7, 0, 7, 6                            ; sustain
    .byte 4, 2, 4, 8                            ; decay
    .byte 0, 0, FX_UNI, FX_PWM|FX_VIB|FX_UNI    ; effects
def_tempo:  .byte 112
.macro BLK dst, len, rom, old
    .addr dst
    .byte len
    .addr rom, old
.endmacro
sv_blocks:
    BLK ua_len,   4,  def_ua_len, OLD+4
    BLK ua_steps, 64, def_ua,     OLD+8
    BLK ud_steps, 64, def_ud,     OLD+72
    BLK ub_steps, 64, def_ub,     OLD+136
    BLK us_len,   4,  def_us_len, OLD+200
    BLK us_steps, 64, def_us,     OLD+204
    BLK up_duty,  4,  def_up+0,   OLD+268
    BLK up_peak,  4,  def_up+4,   OLD+272
    BLK up_sust,  4,  def_up+8,   OLD+276
    BLK up_rate,  4,  def_up+12,  OLD+280
    BLK up_fx,    4,  def_up+16,  OLD+284
    BLK sv_tempo, 1,  def_tempo,  OLD+288
SV_NBLOCKS = (* - sv_blocks) / 7
nmp_arp:  .byte "MY ARP ", 0
nmp_beat: .byte "MY BEAT ", 0
nmp_bass: .byte "MY BASS ", 0
nmp_song: .byte "MY SONG ", 0
nmp_snd:  .byte "MY SND ", 0
nmp_lo:   .lobytes nmp_arp, nmp_beat, nmp_bass, nmp_song, nmp_snd
nmp_hi:   .hibytes nmp_arp, nmp_beat, nmp_bass, nmp_song, nmp_snd

app_entry:  .addr cb_start-1, arp_builder-1, drum_builder-1, bass_builder-1
            .addr song_builder-1, sound_designer-1, metronome-1, garden_toy-1
k_rows:     .byte 6, 6, 6, 8
bx_tab:
    .byte 0, 0, 0, 0, 0, 0, 0, BOX_TL, BOX_H, BOX_H, BOX_H, BOX_H, BOX_H, BOX_H, BOX_TR, 0, 0, 0, 0, 0, 0, 0
    .byte 0, 0, 0, 0, 0, 0, 0, BOX_V, 'F'-$20, 'A'-$20, 'S'-$20, 'T'-$20, 'E'-$20, 'R'-$20, BOX_V, 0, 0, 0, 0, 0, 0, 0
    .byte BOX_TL, BOX_H, BOX_H, BOX_H, BOX_H, BOX_H, BOX_H, BOX_BR, 0, 0, 0, 0, 0, 0, BOX_BL, BOX_H, BOX_H, BOX_H, BOX_H, BOX_H, BOX_H, BOX_TR
    .byte BOX_V, 'F'-$20, 'E'-$20, 'W'-$20, 'E'-$20, 'R'-$20, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 'M'-$20, 'O'-$20, 'R'-$20, 'E'-$20, BOX_V
    .byte BOX_BL, BOX_H, BOX_H, BOX_H, BOX_H, BOX_H, BOX_H, BOX_TR, 0, 0, 0, 0, 0, 0, BOX_TL, BOX_H, BOX_H, BOX_H, BOX_H, BOX_H, BOX_H, BOX_BR
    .byte 0, 0, 0, 0, 0, 0, 0, BOX_V, 'S'-$20, 'L'-$20, 'O'-$20, 'W'-$20, 'E'-$20, 'R'-$20, BOX_V, 0, 0, 0, 0, 0, 0, 0
    .byte 0, 0, 0, 0, 0, 0, 0, BOX_BL, BOX_H, BOX_H, BOX_H, BOX_H, BOX_H, BOX_H, BOX_BR, 0, 0, 0, 0, 0, 0, 0
bx_off:     .byte 0, 22, 44, 66, 88, 110, 132
bx_steps:   .byte "STEPS", 0
bx_bars:    .byte "BARS", 0
k_len_lo:   .lobytes ua_len, ud_len, ub_len, us_len
k_len_hi:   .hibytes ua_len, ud_len, ub_len, us_len
spt_4:      .byte "1/4   ", 0
spt_8:      .byte "1/8   ", 0
spt_16:     .byte "1/16  ", 0
spt_32:     .byte "1/32  ", 0
spd_t_lo:   .lobytes spt_4, spt_8, spt_16, spt_32
spd_t_hi:   .hibytes spt_4, spt_8, spt_16, spt_32
dst_h:      .byte "HALF  ", 0
dst_s:      .byte "SAME  ", 0
dst_d:      .byte "DOUBLE", 0
dspd_t_lo:  .lobytes dst_h, dst_s, dst_d
dspd_t_hi:  .hibytes dst_h, dst_s, dst_d
k_mono:     .byte 1, 0, 1, 1
k_steps_lo: .lobytes ua_steps, ud_steps, ub_steps, us_steps
k_steps_hi: .hibytes ua_steps, ud_steps, ub_steps, us_steps
k_text_lo:  .lobytes bd_text_arp, bd_text_drum, bd_text_bass, bd_text_song
k_text_hi:  .hibytes bd_text_arp, bd_text_drum, bd_text_bass, bd_text_song
bass_k:     .byte 0, 2, 0, 1, 2, 0              ; bass values 1-6: chord tone
bass_oct:   .byte <-12, <-12, 0, 0, 0, 12       ;                  and octave
vis_dirs:   .byte 1, 2, 3, 4, 5, 6, 7, 8
vis_next:   .byte 4,5,3,1, 4,3,6,4, 5,3,5,1, 0,4,1,5, 0,5,3,0, 3,1,4,2, 0,2,0,5, 3,5,4,0
sd_ptr_lo:  .lobytes up_peak, up_sust, up_rate
sd_ptr_hi:  .hibytes up_peak, up_sust, up_rate
sd_lo:      .byte 1, 0, 1
sd_hi:      .byte 15, 15, 15
sd_fxbit:   .byte FX_VIB, FX_PWM, FX_UNI, FX_BLIP, FX_ZAP, FX_TREM, FX_SWELL
du_12:      .byte "12%", 0
du_25:      .byte "25%", 0
du_50:      .byte "50%", 0
du_75:      .byte "75%", 0
duty_lo:    .lobytes du_12, du_25, du_50, du_75
duty_hi:    .hibytes du_12, du_25, du_50, du_75
s_on3:      .byte "ON ", 0
s_off3:     .byte "OFF", 0
song_n0: .byte "OFF", 0
song_lo: .byte <song_n0
            .repeat NUM_SLOTS, I
                .lobytes sv_names + NM_SIZE*(3*NUM_SLOTS + I)
            .endrepeat
song_hi: .byte >song_n0
            .repeat NUM_SLOTS, I
                .hibytes sv_names + NM_SIZE*(3*NUM_SLOTS + I)
            .endrepeat
bass_n0: .byte "PLAIN", 0
bass_lo: .byte <bass_n0
            .repeat NUM_SLOTS, I
                .lobytes sv_names + NM_SIZE*(2*NUM_SLOTS + I)
            .endrepeat
bass_hi: .byte >bass_n0
            .repeat NUM_SLOTS, I
                .hibytes sv_names + NM_SIZE*(2*NUM_SLOTS + I)
            .endrepeat
prog_dirs:  .byte 1, 6, 4, 5            ; I, vi, IV, V
drow_bit:   .byte DR_KICK, DR_SNARE, DR_CLAP, DR_HAT, DR_OPEN, DR_GHOST
bitmask16_lo: .byte 1,2,4,8,16,32,64,128, 0,0,0,0,0,0,0,0
bitmask16_hi: .byte 0,0,0,0,0,0,0,0, 1,2,4,8,16,32,64,128
step_col:   .repeat 16, I
                .byte GRID_COL + I + I / 4
            .endrepeat
s_playing:  .byte "PLAYING", 0
pg_ids:     ; the lines of each settings page
pg_ids_bd:  .byte P_PLAY, P_SLOT, P_LEN, P_SPEED, P_TEMPO, P_NAME, P_EXIT
pg_ids_sg:  .byte P_PLAY, P_SLOT, P_LEN, P_TEMPO, P_NAME, P_EXIT
pg_ids_sd:  .byte P_PLAY, P_SLOT, P_NAME, P_EXIT
pg_ids_gd:  .byte P_CLEAR, P_EXIT
pg_off:     .byte 0, 0, 0, pg_ids_sg-pg_ids, pg_ids_sd-pg_ids, pg_ids_gd-pg_ids
pg_cnt:     .byte 7, 7, 7, 6, 4, 2
pl_speed:   .byte "SPEED", 0
pl_tempo:   .byte "TEMPO", 0
pl_clear:   .byte "CLEAR", 0
s_a_hint:   .byte "(A)", 0
pl_play:    .byte "PLAY", 0
pl_name:    .byte "NAME", 0
pl_exit:    .byte "EXIT", 0
pg_lab_lo:  .lobytes pl_play, pl_play, pl_play, pl_name, pl_exit, pl_clear, pl_speed, pl_tempo
pg_lab_hi:  .hibytes pl_play, pl_play, pl_play, pl_name, pl_exit, pl_clear, pl_speed, pl_tempo
ps_arp:     .byte "ARP", 0
ps_beat:    .byte "BEAT", 0
ps_bass:    .byte "BASS", 0
ps_song:    .byte "SONG", 0
ps_sound:   .byte "SOUND", 0
pg_slot_lo: .lobytes ps_arp, ps_beat, ps_bass, ps_song, ps_sound
pg_slot_hi: .hibytes ps_arp, ps_beat, ps_bass, ps_song, ps_sound
pn_steps:   .byte "STEPS", 0
pn_tempo:   .byte "TEMPO", 0
pn_bars:    .byte "BARS", 0
pg_len_lo:  .lobytes pn_steps, pn_steps, pn_steps, pn_bars, pn_steps
pg_len_hi:  .hibytes pn_steps, pn_steps, pn_steps, pn_bars, pn_steps
s_nm_hint:  .byte "START: DONE", 0
s_nm_clear: .byte "           ", 0
nm_chars:   .byte " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-!?.&#'"
NM_NCH = * - nm_chars
nm_lo:      .repeat NUM_SLOTS*5, I
                .lobytes sv_names + NM_SIZE * I
            .endrepeat
nm_hi:      .repeat NUM_SLOTS*5, I
                .hibytes sv_names + NM_SIZE * I
            .endrepeat
s_stopped:  .byte "STOPPED", 0

.macro REC row, col, text
    .byte row, col, text, 0
.endmacro

pg_text:
    REC 2, 11, "SETTINGS"
    REC 26, 2, "UP/DOWN PICK   L/R CHANGE"
    REC 28, 2, "A: GO   START: BACK"
    .byte $FF

gd_text:
    REC 1, 13, "GARDEN"
    REC 26, 1, "UP TREE   DOWN BUSH   A FLOWER"
    REC 27, 1, "LEFT GRASS   RIGHT MUSHROOM"
    REC 28, 1, "B SUNFLOWER   START: SETUP"
    .byte $FF
gd_pal:     .byte $0F,$30,$1A,$25, $0F,$17,$1A,$0A, $0F,$17,$1A,$16, $0F,$17,$1A,$28
gd_btn:     .byte $08, $04, $02, $01, BTN_A, BTN_B

launch_text:
    REC 2, 11, "CHORD BOX"
    REC 4, 10, "PICK AN APP"
    REC 7, 9, "CHORD BOX"
    REC 9, 9, "ARPEGGIATOR BUILDER"
    REC 11, 9, "DRUM BUILDER"
    REC 13, 9, "BASS BUILDER"
    REC 15, 9, "SONG BUILDER"
    REC 17, 9, "SOUND DESIGNER"
    REC 19, 9, "METRONOME + TONE"
    REC 21, 9, "GARDEN"
    REC 24, 3, "UP/DOWN PICK   A: START"
    REC 26, 3, "SETTINGS > EXIT: BACK HERE"
    .byte $FF

bd_text_arp:
    REC 2, 6, "ARPEGGIATOR BUILDER"
    REC SPD_ROW, 2, "STEPS"
    REC SPD_ROW, 13, "SPEED"
    REC GRID_ROW+0, 2, "5 UP"
    REC GRID_ROW+1, 2, "3 UP"
    REC GRID_ROW+2, 2, "R UP"
    REC GRID_ROW+3, 2, "5TH"
    REC GRID_ROW+4, 2, "3RD"
    REC GRID_ROW+5, 2, "ROOT"
    REC 27, 1, "B EDIT   SEL PLAY   START MENU"
    .byte $FF

bd_text_drum:
    REC 2, 10, "DRUM BUILDER"
    REC SPD_ROW, 2, "STEPS"
    REC SPD_ROW, 13, "SPEED"
    REC GRID_ROW+0, 2, "KICK"
    REC GRID_ROW+1, 2, "SNAR"
    REC GRID_ROW+2, 2, "CLAP"
    REC GRID_ROW+3, 2, "HAT"
    REC GRID_ROW+4, 2, "OPEN"
    REC GRID_ROW+5, 2, "RIM"
    REC 27, 1, "B EDIT   SEL PLAY   START MENU"
    .byte $FF

bd_text_bass:
    REC 2, 10, "BASS BUILDER"
    REC SPD_ROW, 2, "STEPS"
    REC SPD_ROW, 13, "SPEED"
    REC GRID_ROW+0, 2, "R UP"
    REC GRID_ROW+1, 2, "5TH"
    REC GRID_ROW+2, 2, "3RD"
    REC GRID_ROW+3, 2, "ROOT"
    REC GRID_ROW+4, 2, "5 LO"
    REC GRID_ROW+5, 2, "R LO"
    REC 27, 1, "B EDIT   SEL PLAY   START MENU"
    .byte $FF

bd_text_song:
    REC 2, 10, "SONG BUILDER"
    REC SPD_ROW, 2, "BARS"
    REC SPD_ROW, 13, "TEMPO"
    REC GRID_ROW+0, 2, "I UP"
    REC GRID_ROW+1, 2, "vii"
    REC GRID_ROW+2, 2, "vi"
    REC GRID_ROW+3, 2, "V"
    REC GRID_ROW+4, 2, "IV"
    REC GRID_ROW+5, 2, "iii"
    REC GRID_ROW+6, 2, "ii"
    REC GRID_ROW+7, 2, "I"
    REC 27, 1, "B EDIT   SEL PLAY   START MENU"
    .byte $FF

sd_text:
    REC 2, 9, "SOUND DESIGNER"
    REC SD_ROW+0, 4, "SHAPE"
    REC SD_ROW+2, 4, "VOLUME"
    REC SD_ROW+4, 4, "SUSTAIN"
    REC SD_ROW+6, 4, "DECAY"
    REC SD_ROW+8, 4, "VIBRATO"
    REC SD_ROW+10, 4, "PULSE SWEEP"
    REC SD_ROW+12, 4, "CHORUS"
    REC SD_ROW+14, 4, "BLIP"
    REC SD_ROW+16, 4, "LASER"
    REC SD_ROW+18, 4, "TREMOLO"
    REC SD_ROW+20, 4, "SWELL"
    REC 28, 1, "A CHORD  SEL PLAY  START MENU"
    .byte $FF

mt_text:
    REC 2, 8, "METRONOME + TONE"
    REC 4, 3, "TEMPO IS SHARED BY ALL APPS"
    REC 13, 4, "TEMPO"
    REC 13, 18, "BPM"
    REC 15, 4, "BEATS"
    REC 17, 4, "CLICK"
    REC 19, 4, "TONE"
    REC 21, 4, "TONE ON"
    REC 23, 4, "EXIT"
    REC 23, 14, "(A: APP MENU)"
    REC 26, 1, "UP/DOWN PICK   L/R CHANGE"
    REC 28, 2, "SELECT: TONE ON/OFF"
    .byte $FF

.segment "STUB0"
    MMC1_STUB
.segment "VEC0"
    .addr $FF00, $FF00, $FF00
.segment "STUB"
    MMC1_STUB
