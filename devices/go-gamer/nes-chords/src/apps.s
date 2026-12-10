; ---------------------------------------------------------------------------
; apps.s - the boot menu, the save memory, and the builder apps.
; Included from chords.s; shares its sound engine, NMI and helpers.
;
; Everything made in a builder lives in battery save RAM ($6000), and
; Chord Box lists it next to its own options (MY ARP 1-4, MY BEAT 1-4).
; ---------------------------------------------------------------------------

; ---------------------------------------------------------------- save RAM
.segment "SAVE"
sv_magic:   .res 4      ; "CBX1" once set up
ua_len:     .res 4      ; arp builder: length of each arp (1..16 steps)
ua_steps:   .res 64     ; 4 x 16 steps: 0 rest, 1..6 = chord tone k+1
ud_steps:   .res 64     ; drum builder: 4 x 16 steps of DR_ bits
sv_end:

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
bd_col:     .res 1
q_y:        .res 1
bd_cnt:     .res 1

AB_ROWS   = 6
GRID_ROW  = 8           ; top grid row on screen
GRID_COL  = 8
PH_ROW    = GRID_ROW - 1
CUR_ROW   = GRID_ROW + AB_ROWS
STAT_ROW  = 4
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
    cmp sv_defaults,x
    bne @init
    dex
    bpl :-
    rts
@init:
    ldx #0
:   lda sv_defaults,x
    sta sv_magic,x
    inx
    cpx #(sv_end - sv_magic)
    bne :-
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
    ldx gq_n
    beq @r
    lda PPUSTATUS
:   dex
    lda gq_hi,x
    sta PPUADDR
    lda gq_lo,x
    sta PPUADDR
    lda gq_t,x
    sta PPUDATA
    cpx #0
    bne :-
    stx gq_n
@r: rts

; ---------------------------------------------------------------- boot menu
NUM_APPS = 3

launcher:
    lda #1
    sta menu_on             ; (Chord Box's own screen code stays quiet)
    jsr clear_nt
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
    adc #9
    tax
    pla
    ldy #7
    jmp q_tile

; ---------------------------------------------------------------- builders
; One screen for both: a 6 x 16 grid. Arp builder rows are chord tones
; (top: the 5th an octave up, bottom: the root); drum builder rows are
; kick, snare, clap, hat, open hat, rim.
arp_builder:
    lda #0
    beq builder
drum_builder:
    lda #1
builder:
    sta bd_kind
    lda #0
    sta bd_slot
    sta bd_cur
    sta bd_row
    sta bd_play
    sta bd_bheld
    lda #$FF
    sta bd_ph
    sta bd_dcur
    sta bd_drow
    lda #<bd_text_arp
    ldx #>bd_text_arp
    ldy bd_kind
    beq :+
    lda #<bd_text_drum
    ldx #>bd_text_drum
:   sta ptr
    stx ptr+1
    jsr draw_records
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
    jsr render_on
@loop:
    jsr wait_nmi
    jsr read_pad
    jsr bd_input
    jsr engine_frame
    jsr bd_preview
    jsr bd_redraw
    jmp @loop

; --- input
bd_input:
    lda pad
    and #BTN_B
    beq @bup
    lda bd_bheld
    bne @held
    lda #1                  ; B down
    sta bd_bheld
    lda #0
    sta bd_bused
    jmp @held
@bup:
    lda bd_bheld
    beq @free
    lda #0
    sta bd_bheld
    lda bd_bused
    bne @free
    jsr bd_clear_step       ; a tap of B: clear this step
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
    cmp #AB_ROWS-1
    bcs :+
    inc bd_row
:   lda pad_new
    and #$08                ; up
    beq :+
    lda bd_row
    beq :+
    dec bd_row
:   jmp @ab
@held:                      ; B held: left/right slot, up/down length/tempo
    lda pad_new
    and #$0F
    beq @ab
    sta bd_tmp
    lda #1
    sta bd_bused
    lda bd_tmp
    and #$01
    beq :+
    lda bd_slot
    clc
    adc #1
    and #3
    jsr bd_set_slot
:   lda bd_tmp
    and #$02
    beq :+
    lda bd_slot
    sec
    sbc #1
    and #3
    jsr bd_set_slot
:   lda bd_tmp
    and #$08
    beq :+
    lda #1
    jsr bd_updown
:   lda bd_tmp
    and #$04
    beq @ab
    lda #$FF
    jsr bd_updown
@ab:
    lda pad_new
    and #BTN_A
    beq :+
    jsr bd_toggle
:   lda pad_new
    and #BTN_START
    beq :+
    lda bd_play
    eor #1
    jsr bd_set_play
:   rts

; A = +1 / -1: arp length, or drum tempo (5 BPM steps)
bd_updown:
    sta bd_tmp
    lda #1
    sta bd_stat
    ldx bd_kind
    bne @tempo
    ldx bd_slot
    lda ua_len,x
    clc
    adc bd_tmp
    beq @r
    cmp #17
    bcs @r
    sta ua_len,x
    lda #$FF                ; steps past the end are shown blank
    sta bd_dirty
    sta bd_dirty+1
@r: rts
@tempo:
    lda bd_tmp
    bmi :+
    lda tempo
    clc
    adc #5
    cmp #TEMPO_MAX+1
    bcs @r
    bcc @set
:   lda tempo
    sec
    sbc #5
    cmp #TEMPO_MIN
    bcc @r
@set:
    sta tempo
    jmp set_tinc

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

; this cell: index X = slot*16 + step
bd_index:
    lda bd_slot
    asl a
    asl a
    asl a
    asl a
    ora bd_cur
    tax
    rts

bd_toggle:
    jsr bd_index
    lda bd_kind
    bne @drum
    lda #AB_ROWS            ; chord tone of this row + 1 (top row: k = 5)
    sec
    sbc bd_row
    cmp ua_steps,x
    bne :+
    lda #0                  ; same note again: a rest
:   sta ua_steps,x
    jmp bd_dirty_cur
@drum:
    ldy bd_row
    lda ud_steps,x
    eor drow_bit,y
    sta ud_steps,x
    jmp bd_dirty_cur

bd_clear_step:
    jsr bd_index
    lda #0
    ldy bd_kind
    bne :+
    sta ua_steps,x
    jmp bd_dirty_cur
:   sta ud_steps,x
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
    lda bd_kind             ; stop
    bne :+
    jmp chord_off
:   lda #0
    jmp drum_set

; start (or switch) the sound for this slot
bd_sound:
    lda bd_kind
    bne @drum
    lda #ST_USER
    clc
    adc bd_slot
    sta style
    lda #0
    sta bd_bar
    sta bd_chord
    lda beat_pos
    sta bd_lastbp
    lda #1                  ; the I chord
    jmp apply_dir
@drum:
    lda #NUM_BUILTIN_DRUMS
    clc
    adc bd_slot
    ldx drum_pat
    sta drum_pat
    cpx #0
    bne :+
    jmp drum_sync
:   rts

; arp preview walks I - vi - IV - V, two bars each
bd_preview:
    lda bd_play
    beq @r
    lda bd_kind
    bne @r
    lda beat_pos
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
    cmp #GQ_SIZE-12
    bcs @r
    lda #0
    sta bd_stat
    lda bd_slot             ; slot number
    clc
    adc #'1' - $20
    ldx #STAT_ROW
    ldy #7
    jsr q_tile
    lda bd_kind
    bne @tempo
    ldx bd_slot
    lda ua_len,x
    jsr q_num3
    jmp @num
@tempo:
    lda tempo
    jsr q_num3
@num:
    ldx #STAT_ROW
    ldy #17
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

; A = the step playing now, or $FF
bd_playstep:
    lda bd_play
    beq @none
    lda bd_kind
    bne @drum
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

; queue the 6 cells of step X
bd_draw_col:
    stx bd_tmp
    lda step_col,x
    sta bd_col
    lda bd_slot
    asl a
    asl a
    asl a
    asl a
    ora bd_tmp
    tax
    lda bd_kind
    bne @drum
    lda ua_steps,x
    sta tmp3                ; this step's tone + 1
    ldx bd_slot
    lda bd_tmp
    cmp ua_len,x
    bcc :+
    lda #$FF                ; past the end: blank
    sta tmp3
:   ldx #0
@ar:
    lda tmp3
    cmp #$FF
    beq @blank
    lda #AB_ROWS
    sec
    stx tmp4
    sbc tmp4
    cmp tmp3
    beq @on
    lda #T_OFF
    bne @put
@on:
    lda #T_ON
    bne @put
@blank:
    lda #0
    jsr bd_curtile
    jmp @put2
@put:
    jsr bd_curtile
@put2:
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
    cpx #AB_ROWS
    bne @ar
    rts
@drum:
    lda ud_steps,x
    sta tmp3
    ldx #0
@dr:
    lda tmp3
    and drow_bit,x
    beq :+
    lda #T_ON
    bne :++
:   lda #T_OFF
:   jsr bd_curtile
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
    cpx #AB_ROWS
    bne @dr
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

; ---------------------------------------------------------------- data
sv_defaults:
    .byte "CBX1"
    .byte 8, 8, 16, 16
    ; arp 1: up and back over the octave
    .byte 1,2,3,4,3,2,4,3, 0,0,0,0,0,0,0,0
    ; arp 2: broken chord
    .byte 1,3,2,3,4,3,2,3, 0,0,0,0,0,0,0,0
    ; arp 3: with rests
    .byte 1,0,2,0,3,4,0,3, 2,0,1,0,6,0,5,0
    ; arp 4: two octaves up and down
    .byte 1,2,3,4,5,6,5,4, 3,2,1,2,3,4,5,6
    ; beat 1: rock
    .byte 1|4,0,4,0, 2|4,0,4,0, 1|4,0,1|4,0, 2|4,0,4,4
    ; beat 2: four on the floor, clap, open hats
    .byte 1,0,8,0, 1|32,0,8,0, 1,0,8,0, 1|32,0,8,4
    ; beat 3: a start
    .byte 1,0,0,0, 0,0,0,0, 2,0,0,0, 0,0,0,0
    ; beat 4: empty
    .byte 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0

app_entry:  .addr cb_start-1, arp_builder-1, drum_builder-1
prog_dirs:  .byte 1, 6, 4, 5            ; I, vi, IV, V
drow_bit:   .byte DR_KICK, DR_SNARE, DR_CLAP, DR_HAT, DR_OPEN, DR_GHOST
bitmask16_lo: .byte 1,2,4,8,16,32,64,128, 0,0,0,0,0,0,0,0
bitmask16_hi: .byte 0,0,0,0,0,0,0,0, 1,2,4,8,16,32,64,128
step_col:   .repeat 16, I
                .byte GRID_COL + I + I / 4
            .endrepeat
s_playing:  .byte "PLAYING", 0
s_stopped:  .byte "STOPPED", 0

.macro REC row, col, text
    .byte row, col, text, 0
.endmacro

launch_text:
    REC 3, 11, "CHORD BOX"
    REC 5, 9, "PICK AN APP"
    REC 9, 9, "CHORD BOX"
    REC 11, 9, "ARP BUILDER"
    REC 13, 9, "DRUM BUILDER"
    REC 22, 3, "UP/DOWN PICK   A: START"
    REC 24, 3, "RESET: BACK TO THIS MENU"
    .byte $FF

bd_text_arp:
    REC 2, 10, "ARP BUILDER"
    REC STAT_ROW, 2, "ARP"
    REC STAT_ROW, 10, "STEPS"
    REC GRID_ROW+0, 2, "5 UP"
    REC GRID_ROW+1, 2, "3 UP"
    REC GRID_ROW+2, 2, "R UP"
    REC GRID_ROW+3, 2, "5TH"
    REC GRID_ROW+4, 2, "3RD"
    REC GRID_ROW+5, 2, "ROOT"
    REC 17, 2, "A NOTE   B CLEAR   START PLAY"
    REC 19, 2, "B+LEFT/RIGHT: ARP 1-4"
    REC 21, 2, "B+UP/DOWN: NUMBER OF STEPS"
    REC 23, 2, "CHORD BOX: ARP > MY ARP 1-4"
    REC 25, 2, "SAVED AS YOU GO.  RESET: MENU"
    .byte $FF

bd_text_drum:
    REC 2, 10, "DRUM BUILDER"
    REC STAT_ROW, 2, "BEAT"
    REC STAT_ROW, 10, "TEMPO"
    REC GRID_ROW+0, 2, "KICK"
    REC GRID_ROW+1, 2, "SNAR"
    REC GRID_ROW+2, 2, "CLAP"
    REC GRID_ROW+3, 2, "HAT"
    REC GRID_ROW+4, 2, "OPEN"
    REC GRID_ROW+5, 2, "RIM"
    REC 17, 2, "A HIT   B CLEAR   START PLAY"
    REC 19, 2, "B+LEFT/RIGHT: BEAT 1-4"
    REC 21, 2, "B+UP/DOWN: TEMPO"
    REC 23, 2, "CHORD BOX: DRUM > MY BEAT 1-4"
    REC 25, 2, "SAVED AS YOU GO.  RESET: MENU"
    .byte $FF

.segment "STUB0"
    MMC1_STUB
.segment "VEC0"
    .addr $FF00, $FF00, $FF00
.segment "STUB"
    MMC1_STUB
