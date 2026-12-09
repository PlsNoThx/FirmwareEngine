; ---------------------------------------------------------------------------
; Go Gamer Chord Box - a d-pad chord instrument for the NES sound chip.
;
; Plain NROM (mapper 0) ROM: runs in any NES emulator, and is the program we
; would later put on the Go Gamer's own flash chip.
;
; Controls
;   D-pad (8 ways)   play the chord on that scale degree
;                    Up I, Up-Right ii, Right iii, Down-Right IV,
;                    Down V, Down-Left vi, Left vii, Up-Left I (octave up)
;   A (hold)         flip major <-> minor
;   B (hold)         add the 7th
;   A+B (hold)       sus4
;   Start (tap)      next key round the circle of fifths
;   Start + Up/Down  octave       Start + Left/Right  mode
;   Select (tap)     play style   (Select stands in for the Go Gamer's Reset)
;   Select + Up/Down tempo        Select + Left/Right sound
; ---------------------------------------------------------------------------

PPUCTRL   = $2000
PPUMASK   = $2001
PPUSTATUS = $2002
PPUSCROLL = $2005
PPUADDR   = $2006
PPUDATA   = $2007
JOY1      = $4016

BTN_A      = $80
BTN_B      = $40
BTN_SELECT = $20
BTN_START  = $10

SETTLE     = 1          ; d-pad must hold still this many extra frames

NUM_MODES   = 5
NUM_STYLES  = 4
NUM_PATCHES = 5
NUM_TEMPOS  = 8

; row ids (each has a 32-byte buffer and is copied to the screen in vblank)
ROW_KEY   = 0
ROW_BIG0  = 1
ROW_BIG1  = 2
ROW_NUM   = 3
ROW_KB0   = 4
ROW_KB1   = 5
ROW_KB2   = 6
ROW_STYLE = 7
ROW_SOUND = 8
NUM_ROWS  = 9

KB_COL    = 9

.segment "HEADER"
    .byte "NES", $1A
    .byte 2             ; 2 x 16 KB PRG
    .byte 1             ; 1 x 8 KB CHR
    .byte $00, $00      ; mapper 0
    .byte 0,0,0,0,0,0,0,0

.segment "ZEROPAGE"
nmi_flag:   .res 1
nmi_budget: .res 1
nptr:       .res 2
ptr:        .res 2
ptr2:       .res 2
tmp:        .res 1
tmp2:       .res 1
tmp3:       .res 1
tmp4:       .res 1
pad:        .res 1
pad_prev:   .res 1
pad_new:    .res 1
cand:       .res 1
cand_cnt:   .res 1
dir:        .res 1
mods:       .res 1
start_used: .res 1
sel_used:   .res 1
key:        .res 1
mode:       .res 1
octave:     .res 1
style:      .res 1
patch:      .res 1
tempo:      .res 1
; current chord
degree:     .res 1
has7:       .res 1
iv3:        .res 1
iv5:        .res 1
iv7:        .res 1
quality:    .res 1      ; 0 maj 1 min 2 dim 3 aug 4 sus
sevcode:    .res 1      ; 0 none, 1 dim7th(9), 2 minor 7th(10), 3 major 7th(11)
rootoff:    .res 1
rootpc:     .res 1
rootm:      .res 1
bassm:      .res 1
bv1:        .res 1
bv2:        .res 1
seq:        .res 5
seqlen:     .res 1
; voices
gate:       .res 1
vnote:      .res 2
vvol:       .res 2
vgate:      .res 2
vdcnt:      .res 2
vlasthi:    .res 2
vprev:      .res 2
trinote:    .res 1
trion:      .res 1
trilasthi:  .res 1
echo:       .res 1
stepcnt:    .res 1
stepi:      .res 1
strum_t:    .res 1
spellflat:  .res 1
dirty:      .res NUM_ROWS
lit:        .res 12
sblen:      .res 1
sb:         .res 20

.segment "BSS"
rowbuf:     .res NUM_ROWS * 32

.include "gen.inc"

.segment "CODE"

; ---------------------------------------------------------------- reset
reset:
    sei
    cld
    ldx #$40
    stx $4017
    ldx #$FF
    txs
    inx
    stx PPUCTRL
    stx PPUMASK
    stx $4010
    bit PPUSTATUS
@vb1:
    bit PPUSTATUS
    bpl @vb1
    lda #0
@clr:
    sta $0000,x
    sta $0100,x
    sta $0200,x
    sta $0300,x
    sta $0400,x
    sta $0500,x
    sta $0600,x
    sta $0700,x
    inx
    bne @clr
@vb2:
    bit PPUSTATUS
    bpl @vb2

    ; palettes
    lda PPUSTATUS
    lda #$3F
    sta PPUADDR
    lda #$00
    sta PPUADDR
    ldx #0
@pal:
    lda palette,x
    sta PPUDATA
    inx
    cpx #32
    bne @pal

    ; clear nametable 0 and its attributes
    lda #$20
    sta PPUADDR
    lda #$00
    sta PPUADDR
    ldx #4
    ldy #0
    lda #0
@nt:
    sta PPUDATA
    iny
    bne @nt
    dex
    bne @nt

    jsr draw_static

    ; default settings
    lda #4
    sta octave
    lda #3
    sta tempo
    lda #60
    sta vnote
    sta vnote+1
    sta trinote
    lda #$FF
    sta vlasthi
    sta vlasthi+1
    sta trilasthi
    jsr reset_vprev

    ; APU
    lda #$0F
    sta $4015
    lda #$30
    sta $4000
    sta $4004
    lda #$08
    sta $4001
    sta $4005
    lda #$80
    sta $4008
    lda #$00
    sta $400A
    lda #$08
    sta $400B

    jsr refresh_status
    jsr show_ready
    jsr build_keyboard
    jsr flush_all

    lda #$80
    sta PPUCTRL
    lda #0
    sta PPUSCROLL
    sta PPUSCROLL
    lda #%00001010
    sta PPUMASK

main:
    jsr wait_nmi
    jsr read_pad
    jsr handle_input
    jsr audio_tick
    jsr audio_out
    jmp main

; ---------------------------------------------------------------- nmi
nmi:
    pha
    txa
    pha
    tya
    pha
    lda #3
    sta nmi_budget
    ldx #0
@lp:
    lda dirty,x
    beq @next
    lda #0
    sta dirty,x
    jsr write_row
    dec nmi_budget
    beq @done
@next:
    inx
    cpx #NUM_ROWS
    bne @lp
@done:
    lda #0
    sta PPUSCROLL
    sta PPUSCROLL
    lda #$80
    sta PPUCTRL
    lda #1
    sta nmi_flag
    pla
    tay
    pla
    tax
    pla
irq:
    rti

; X = row id. Copies the row buffer to the screen. Keeps X.
write_row:
    lda PPUSTATUS
    lda rowppu_hi,x
    sta PPUADDR
    lda rowppu_lo,x
    sta PPUADDR
    lda rowoff_lo,x
    sta nptr
    lda rowoff_hi,x
    sta nptr+1
    ldy #0
@l:
    lda (nptr),y
    sta PPUDATA
    iny
    cpy #32
    bne @l
    rts

flush_all:
    ldx #0
@l:
    jsr write_row
    lda #0
    sta dirty,x
    inx
    cpx #NUM_ROWS
    bne @l
    rts

wait_nmi:
    lda #0
    sta nmi_flag
@w:
    lda nmi_flag
    beq @w
    rts

; static text, written once with rendering off
draw_static:
    ldx #0
@rec:
    lda static_text,x
    cmp #$FF
    beq @done
    sta PPUADDR
    inx
    lda static_text,x
    sta PPUADDR
    inx
@ch:
    lda static_text,x
    inx
    cmp #0
    beq @rec
    sec
    sbc #$20
    sta PPUDATA
    jmp @ch
@done:
    rts

; ---------------------------------------------------------------- input
read_pad:
    lda pad
    sta pad_prev
    lda #1
    sta JOY1
    sta pad
    lsr a
    sta JOY1
@l:
    lda JOY1
    and #%00000011
    cmp #1
    rol pad
    bcc @l
    lda pad_prev
    eor #$FF
    and pad
    sta pad_new
    rts

handle_input:
    ; --- Start: tap = next key, hold = modifier
    lda pad_new
    and #BTN_START
    beq :+
    lda #0
    sta start_used
:   lda pad_prev
    and #BTN_START
    beq @no_start_rel
    lda pad
    and #BTN_START
    bne @no_start_rel
    lda start_used
    bne @no_start_rel
    lda key
    clc
    adc #7
    cmp #12
    bcc :+
    sbc #12
:   sta key
    jsr refresh_status
@no_start_rel:
    ; --- Select: tap = next style, hold = modifier
    lda pad_new
    and #BTN_SELECT
    beq :+
    lda #0
    sta sel_used
:   lda pad_prev
    and #BTN_SELECT
    beq @no_sel_rel
    lda pad
    and #BTN_SELECT
    bne @no_sel_rel
    lda sel_used
    bne @no_sel_rel
    inc style
    lda style
    cmp #NUM_STYLES
    bcc :+
    lda #0
    sta style
:   jsr refresh_status
@no_sel_rel:
    ; --- d-pad with a short settle so diagonals register cleanly
    lda pad
    and #$0F
    tax
    lda dirtab,x
    cmp cand
    beq @same
    sta cand
    lda #0
    sta cand_cnt
    jmp @dir_done
@same:
    lda cand_cnt
    cmp #SETTLE+1
    bcs @dir_done
    inc cand_cnt
    lda cand_cnt
    cmp #SETTLE
    bne @dir_done
    lda cand
    cmp dir
    beq @dir_done
    sta dir
    jsr on_dir
@dir_done:
    ; --- A/B changes while a chord is held re-voice it
    lda pad
    and #(BTN_A|BTN_B)
    cmp mods
    beq @r
    sta mods
    lda gate
    beq @r
    lda pad
    and #(BTN_START|BTN_SELECT)
    bne @r
    jsr compute_chord
    jsr chord_retune
    jsr show_chord
@r:
    rts

on_dir:
    lda pad
    and #BTN_START
    beq @no_start
    lda #1
    sta start_used
    lda dir
    cmp #1
    bne :+
    lda octave
    cmp #5
    bcs @x
    inc octave
    jmp @oct
:   cmp #5
    bne :+
    lda octave
    cmp #3
    bcc @x
    dec octave
    jmp @oct
:   cmp #3
    bne :+
    inc mode
    lda mode
    cmp #NUM_MODES
    bcc @chg
    lda #0
    sta mode
    jmp @chg
:   cmp #7
    bne @x
    dec mode
    bpl @chg
    lda #NUM_MODES-1
    sta mode
    jmp @chg
@oct:
    jsr reset_vprev
@chg:
    jmp refresh_status
@x:
    rts

@no_start:
    lda pad
    and #BTN_SELECT
    beq @play
    lda #1
    sta sel_used
    lda dir
    cmp #1
    bne :+
    lda tempo
    cmp #NUM_TEMPOS-1
    bcs @x
    inc tempo
    jmp @chg
:   cmp #5
    bne :+
    lda tempo
    beq @x
    dec tempo
    jmp @chg
:   cmp #3
    bne :+
    inc patch
    lda patch
    cmp #NUM_PATCHES
    bcc @chg
    lda #0
    sta patch
    jmp @chg
:   cmp #7
    bne @x
    dec patch
    bpl @chg
    lda #NUM_PATCHES-1
    sta patch
    jmp @chg

@play:
    lda dir
    bne :+
    jmp chord_off
:   sec
    sbc #1
    sta degree
    jsr compute_chord
    jsr chord_on
    jmp show_chord

; ---------------------------------------------------------------- theory
; Builds the chord for `degree` in key/mode/octave with the A/B modifiers.
compute_chord:
    ldx mode
    lda modes_lo,x
    sta ptr
    lda modes_hi,x
    sta ptr+1
    lda degree
    cmp #7
    bne :+
    lda #0
:   tay
    lda (ptr),y
    sta rootoff
    iny
    iny
    lda (ptr),y
    sec
    sbc rootoff
    sta iv3
    iny
    iny
    lda (ptr),y
    sec
    sbc rootoff
    sta iv5
    iny
    iny
    lda (ptr),y
    sec
    sbc rootoff
    sta iv7
    lda degree
    cmp #7
    bne :+
    lda rootoff
    clc
    adc #12
    sta rootoff
:
    lda #0
    sta has7
    lda pad
    and #(BTN_A|BTN_B)
    cmp #(BTN_A|BTN_B)
    bne @not_sus
    lda #5
    sta iv3
    lda #7
    sta iv5
    lda #4
    sta quality
    jmp @q_done
@not_sus:
    cmp #BTN_B
    bne :+
    lda #1
    sta has7
    jmp @qual
:   cmp #BTN_A
    bne @qual
    lda iv3                 ; flip major <-> minor, perfect fifth
    cmp #4
    beq :+
    lda #4
    sta iv3
    jmp @fix5
:   lda #3
    sta iv3
@fix5:
    lda #7
    sta iv5
@qual:
    lda iv3
    cmp #4
    bne @minor
    lda iv5
    cmp #8
    beq @aug
    lda #0
    beq @setq
@aug:
    lda #3
    bne @setq
@minor:
    lda iv5
    cmp #6
    beq @dim
    lda #1
    bne @setq
@dim:
    lda #2
@setq:
    sta quality
@q_done:
    lda has7
    beq :+
    lda iv7
    sec
    sbc #8
:   sta sevcode

    lda key
    clc
    adc rootoff
@m12:
    cmp #12
    bcc :+
    sbc #12
    jmp @m12
:   sta rootpc

    ldx octave
    lda oct12,x
    clc
    adc key
    clc
    adc rootoff
    sta rootm
    lda bassbase,x
    clc
    adc rootpc
    sta bassm

    ; arpeggio sequence: root, 3rd, 5th, (7th), root+12
    lda rootm
    sta seq
    clc
    adc iv3
    sta seq+1
    lda rootm
    clc
    adc iv5
    sta seq+2
    ldx #3
    lda has7
    beq :+
    lda rootm
    clc
    adc iv7
    sta seq+3
    ldx #4
:   lda rootm
    clc
    adc #12
    sta seq,x
    inx
    stx seqlen

    ; voiced upper notes: 3rd + (7th or 5th), nearest to the last chord
    lda rootm
    clc
    adc iv3
    ldx #0
    jsr vlead
    sta bv1
    lda has7
    beq :+
    lda iv7
    jmp :++
:   lda iv5
:   clc
    adc rootm
    ldx #1
    jsr vlead
    sta bv2

    ; lit keys
    ldx #11
    lda #0
:   sta lit,x
    dex
    bpl :-
    lda #0
    jsr lit_interval
    lda iv3
    jsr lit_interval
    lda iv5
    jsr lit_interval
    lda has7
    beq :+
    lda iv7
    jsr lit_interval
:   rts

; A = interval above root -> lights that pitch class
lit_interval:
    clc
    adc rootpc
@m:
    cmp #12
    bcc :+
    sbc #12
    jmp @m
:   tax
    lda #1
    sta lit,x
    rts

; A = note, X = voice. Moves it by octaves to sit nearest the voice's last
; note, then keeps it inside the current octave's window. Returns A.
vlead:
    sta tmp
@down:
    lda tmp
    sec
    sbc vprev,x
    bmi @up
    cmp #7
    bcc @range
    lda tmp
    sbc #12
    sta tmp
    jmp @down
@up:
    lda vprev,x
    sec
    sbc tmp
    cmp #7
    bcc @range
    lda tmp
    clc
    adc #12
    sta tmp
    jmp @down
@range:
    ldy octave
    lda oct12,y
    sec
    sbc #2
    sta tmp2
@lo:
    lda tmp
    cmp tmp2
    bcs @hi_set
    adc #12
    sta tmp
    jmp @lo
@hi_set:
    lda tmp2
    clc
    adc #22
    sta tmp2
@hi:
    lda tmp
    cmp tmp2
    bcc @ok
    beq @ok
    sbc #12
    sta tmp
    jmp @hi
@ok:
    lda tmp
    sta vprev,x
    rts

reset_vprev:
    ldx octave
    lda oct12,x
    clc
    adc #4
    sta vprev
    clc
    adc #3
    sta vprev+1
    rts

; ---------------------------------------------------------------- voices
chord_on:
    lda #1
    sta gate
    sta stepcnt
    lda #0
    sta stepi
    sta strum_t
    sta echo
    lda style
    bne @not_block
    ldx #0
    lda bv1
    jsr pulse_trig
    ldx #1
    lda bv2
    jsr pulse_trig
    lda bassm
    jmp tri_on
@not_block:
    ldx #0
    jsr pulse_release
    ldx #1
    jsr pulse_release
    lda style
    cmp #3
    beq :+              ; oom-pah starts its bass on the first step
    lda bassm
    jmp tri_on
:   rts

; A/B pressed while holding: glide the sounding notes to the new chord
chord_retune:
    lda style
    cmp #2
    bcs @steps          ; arp / oom-pah pick up the new notes next step
    lda bv1
    sta vnote
    lda bv2
    sta vnote+1
    lda bassm
    jmp tri_on
@steps:
    lda style
    cmp #3
    beq :+
    lda bassm
    jmp tri_on
:   rts

chord_off:
    lda #0
    sta gate
    ldx #0
    jsr pulse_release
    ldx #1
    jsr pulse_release
    jmp tri_off

; X = channel, A = note
pulse_trig:
    sta vnote,x
    ldy patch
    lda p_peak,y
    sta vvol,x
    lda p_rate,y
    sta vdcnt,x
    lda #1
    sta vgate,x
    lda #$FF
    sta vlasthi,x
    rts

pulse_release:
    lda #0
    sta vgate,x
    rts

tri_on:
    sta trinote
    lda #1
    sta trion
    rts

tri_off:
    lda #0
    sta trion
    rts

; per-frame sequencing (strum, arpeggio, oom-pah) and envelopes
audio_tick:
    lda gate
    bne :+
    jmp env
:   lda style
    cmp #1
    beq @strum
    cmp #2
    beq @arp
    cmp #3
    beq @oom
    jmp env

@strum:
    lda strum_t
    cmp #3
    bne :+
    ldx #0
    lda bv1
    jsr pulse_trig
:   lda strum_t
    cmp #6
    bne :+
    ldx #1
    lda bv2
    jsr pulse_trig
:   lda strum_t
    cmp #10
    bcs :+
    inc strum_t
:   jmp env

@arp:
    dec stepcnt
    bne @to_env
    ldx tempo
    lda tempo_frames,x
    sta stepcnt
    ldy stepi
    lda seq,y
    ldx #0
    jsr pulse_trig
    lda echo
    beq @first
    ldy stepi
    bne :+
    ldy seqlen
:   dey
    lda seq,y
    ldx #1
    jsr pulse_trig
@first:
    lda #1
    sta echo
    inc stepi
    lda stepi
    cmp seqlen
    bcc @to_env
    lda #0
    sta stepi
@to_env:
    jmp env

@oom:
    dec stepcnt
    bne @to_env
    ldx tempo
    lda tempo_frames,x
    asl a               ; oom-pah steps are 8th notes
    sta stepcnt
    lda stepi
    and #1
    bne @pah
    lda bassm           ; "oom": root in the bass, chord rests
    jsr tri_on
    ldx #0
    jsr pulse_release
    ldx #1
    jsr pulse_release
    jmp @oom_next
@pah:
    lda bassm           ; "pah": fifth in the bass + chord stab
    clc
    adc iv5
    cmp #36
    bcc :+
    sec
    sbc #12
:   jsr tri_on
    ldx #0
    lda bv1
    jsr pulse_trig
    ldx #1
    lda bv2
    jsr pulse_trig
@oom_next:
    inc stepi
    jmp env

env:
    ldx #0
@el:
    lda vgate,x
    beq @rel
    jsr sust_rate
    lda vvol,x
    cmp tmp
    beq @en
    bcc @en
    dec vdcnt,x
    bne @en
    lda tmp2
    sta vdcnt,x
    dec vvol,x
    jmp @en
@rel:
    lda vvol,x
    beq @en
    dec vvol,x
@en:
    inx
    cpx #2
    bne @el
    rts

; tmp = sustain level, tmp2 = decay rate for the current patch/style. Keeps X.
sust_rate:
    ldy patch
    lda p_sust,y
    sta tmp
    lda p_rate,y
    sta tmp2
    lda style
    cmp #3
    bne :+
    lda #0
    sta tmp
    lda #2
    sta tmp2
:   rts

; write the APU registers from the voice state
audio_out:
    ldx #0
    lda #0
    sta tmp3            ; register offset 0 / 4
@ch:
    lda vnote,x
    sec
    sbc #24
    tay
    lda per_lo,y
    sta tmp4
    lda per_hi,y
    ldy tmp3
    pha
    lda tmp4
    sta $4002,y
    pla
    cmp vlasthi,x
    beq :+
    sta vlasthi,x
    ora #$08
    sta $4003,y
:   lda vvol,x
    cpx #1
    bne :+
    pha
    lda style
    cmp #2
    bne @full
    pla
    lsr a               ; arp echo voice at half volume
    pha
@full:
    pla
:   sta tmp4
    ldy patch
    lda p_duty,y
    ora #$30
    ora tmp4
    ldy tmp3
    sta $4000,y
    lda #4
    sta tmp3
    inx
    cpx #2
    bne @ch

    lda trion
    beq @trioff
    lda #$FF
    sta $4008
    lda trinote
    sec
    sbc #12
    tay
    lda per_lo,y
    sta $400A
    lda per_hi,y
    cmp trilasthi
    beq :+
    sta trilasthi
    ora #$08
    sta $400B
:   rts
@trioff:
    lda #$80
    sta $4008
    rts

; ---------------------------------------------------------------- display
; string builder
sb_reset:
    lda #0
    sta sblen
    rts

sb_char:
    ldy sblen
    sta sb,y
    inc sblen
    rts

; ptr -> zero-terminated string
sb_str:
    ldy #0
@l:
    lda (ptr),y
    beq @d
    sty tmp
    jsr sb_char
    ldy tmp
    iny
    bne @l
@d:
    rts

; A = pitch class, spelled with sharps or flats
sb_note:
    asl a
    tay
    lda spellflat
    beq @sharp
    lda flat_names,y
    jsr sb_char2
    lda flat_names+1,y
    jmp sb_char2
@sharp:
    lda sharp_names,y
    jsr sb_char2
    lda sharp_names+1,y
sb_char2:
    beq :+
    sty tmp3
    jsr sb_char
    ldy tmp3
:   rts

; X = row id -> ptr
set_rowptr:
    lda rowoff_lo,x
    sta ptr
    lda rowoff_hi,x
    sta ptr+1
    rts

; X = row id
row_clear:
    jsr set_rowptr
    ldy #31
    lda #0
:   sta (ptr),y
    dey
    bpl :-
    rts

; X = row id, Y = column: copy the string builder into the row
row_put:
    sty tmp
    jsr set_rowptr
    ldx #0
    ldy tmp
@l:
    cpx sblen
    beq @d
    lda sb,x
    sec
    sbc #$20
    sta (ptr),y
    iny
    inx
    bne @l
@d:
    rts

; X = row id: centre the string builder in the row
row_center:
    lda #32
    sec
    sbc sblen
    lsr a
    tay
    jmp row_put

calc_spell:
    ldx mode
    lda key
    clc
    adc spell_off,x
    cmp #12
    bcc :+
    sbc #12
:   tax
    lda flatkey,x
    sta spellflat
    rts

; ptr <- table_lo/hi[X] helper is inlined below
refresh_status:
    jsr calc_spell
    ldx #ROW_KEY
    jsr row_clear
    jsr sb_reset
    lda #<s_key
    sta ptr
    lda #>s_key
    sta ptr+1
    jsr sb_str
    lda key
    jsr sb_note
    lda #' '
    jsr sb_char
    ldx mode
    lda mode_lo,x
    sta ptr
    lda mode_hi,x
    sta ptr+1
    jsr sb_str
    ldx #ROW_KEY
    ldy #2
    jsr row_put
    jsr sb_reset
    lda #<s_oct
    sta ptr
    lda #>s_oct
    sta ptr+1
    jsr sb_str
    lda octave
    clc
    adc #'0'
    jsr sb_char
    ldx #ROW_KEY
    ldy #25
    jsr row_put

    ldx #ROW_STYLE
    jsr row_clear
    jsr sb_reset
    lda #<s_style
    sta ptr
    lda #>s_style
    sta ptr+1
    jsr sb_str
    ldx style
    lda style_lo,x
    sta ptr
    lda style_hi,x
    sta ptr+1
    jsr sb_str
    ldx #ROW_STYLE
    ldy #2
    jsr row_put
    jsr sb_reset
    lda #<s_bpm
    sta ptr
    lda #>s_bpm
    sta ptr+1
    jsr sb_str
    ldx tempo
    lda bpm_lo,x
    sta ptr
    lda bpm_hi,x
    sta ptr+1
    jsr sb_str
    ldx #ROW_STYLE
    ldy #22
    jsr row_put

    ldx #ROW_SOUND
    jsr row_clear
    jsr sb_reset
    lda #<s_sound
    sta ptr
    lda #>s_sound
    sta ptr+1
    jsr sb_str
    ldx patch
    lda patch_lo,x
    sta ptr
    lda patch_hi,x
    sta ptr+1
    jsr sb_str
    ldx #ROW_SOUND
    ldy #2
    jsr row_put

    lda #1
    sta dirty+ROW_KEY
    sta dirty+ROW_STYLE
    sta dirty+ROW_SOUND
    rts

show_ready:
    ldx #ROW_BIG0
    jsr row_clear
    ldx #ROW_BIG1
    jsr row_clear
    ldx #ROW_NUM
    jsr row_clear
    jsr sb_reset
    lda #<s_ready
    sta ptr
    lda #>s_ready
    sta ptr+1
    jsr sb_str
    ldx #ROW_NUM
    jsr row_center
    lda #1
    sta dirty+ROW_BIG0
    sta dirty+ROW_BIG1
    sta dirty+ROW_NUM
    rts

show_chord:
    jsr calc_spell
    ; big chord name
    jsr sb_reset
    lda rootpc
    jsr sb_note
    lda quality
    asl a
    asl a
    ora sevcode
    tax
    lda suf_lo,x
    sta ptr
    lda suf_hi,x
    sta ptr+1
    jsr sb_str
    ldx #ROW_BIG0
    jsr row_clear
    ldx #ROW_BIG1
    jsr row_clear
    jsr big_put
    ; roman numeral
    jsr sb_reset
    lda degree
    cmp #7
    bne :+
    lda #0
:   tax
    lda quality
    cmp #1
    beq @lower
    cmp #2
    beq @lower
    lda romu_lo,x
    sta ptr
    lda romu_hi,x
    sta ptr+1
    jmp @rom
@lower:
    lda roml_lo,x
    sta ptr
    lda roml_hi,x
    sta ptr+1
@rom:
    jsr sb_str
    lda quality
    asl a
    asl a
    ora sevcode
    tax
    lda nsuf_lo,x
    sta ptr
    lda nsuf_hi,x
    sta ptr+1
    jsr sb_str
    lda degree
    cmp #7
    bne :+
    lda #<s_up8
    sta ptr
    lda #>s_up8
    sta ptr+1
    jsr sb_str
:   ldx #ROW_NUM
    jsr row_clear
    ldx #ROW_NUM
    jsr row_center
    lda #1
    sta dirty+ROW_BIG0
    sta dirty+ROW_BIG1
    sta dirty+ROW_NUM
    jmp build_keyboard

; draws the string builder in the 2x font, centred on ROW_BIG0/1
big_put:
    ldx #ROW_BIG1
    jsr set_rowptr
    lda ptr
    sta ptr2
    lda ptr+1
    sta ptr2+1
    ldx #ROW_BIG0
    jsr set_rowptr
    lda #16
    sec
    sbc sblen
    tay
    ldx #0
@l:
    cpx sblen
    beq @d
    lda sb,x
    sec
    sbc #$20
    sty tmp
    tay
    lda bigmap,y
    ldy tmp
    sta (ptr),y
    clc
    adc #2
    sta (ptr2),y
    iny
    sec
    sbc #1
    sta (ptr),y
    clc
    adc #2
    sta (ptr2),y
    iny
    inx
    bne @l
@d:
    rts

; one-octave keyboard with the chord tones lit
build_keyboard:
    ldx #ROW_KB0
    jsr row_clear
    ldx #ROW_KB1
    jsr row_clear
    ldx #ROW_KB2
    jsr row_clear
    lda #0
    sta tmp4            ; white key index
@key:
    ; white lit?
    ldx tmp4
    lda white_pc,x
    tax
    lda lit,x
    sta tmp3            ; w (0/1)
    ; left half: black state from left_black
    ldx tmp4
    lda left_black,x
    jsr black_state     ; A = 0/1/2
    asl a
    ora tmp3            ; b*2 + w
    sta tmp2
    lda tmp4
    asl a
    clc
    adc #KB_COL
    sta tmp             ; column
    lda tmp2
    clc
    adc #KB_TA
    ldx #ROW_KB0
    jsr put_tile
    lda tmp2
    clc
    adc #KB_TB
    ldx #ROW_KB1
    jsr put_tile
    lda tmp3
    clc
    adc #KB_BOT
    ldx #ROW_KB2
    jsr put_tile
    ; right half
    inc tmp
    ldx tmp4
    lda right_black,x
    jsr black_state
    asl a
    ora tmp3
    clc
    adc #6
    sta tmp2
    clc
    adc #KB_TA
    ldx #ROW_KB0
    jsr put_tile
    lda tmp2
    clc
    adc #KB_TB
    ldx #ROW_KB1
    jsr put_tile
    lda tmp3
    clc
    adc #KB_BOT+2
    ldx #ROW_KB2
    jsr put_tile
    inc tmp4
    lda tmp4
    cmp #7
    bne @key
    lda #1
    sta dirty+ROW_KB0
    sta dirty+ROW_KB1
    sta dirty+ROW_KB2
    rts

; A = black key pitch class or $FF -> A = 0 none, 1 black, 2 black lit
black_state:
    cmp #$FF
    bne :+
    lda #0
    rts
:   tax
    lda lit,x
    clc
    adc #1
    rts

; A = tile, X = row id, tmp = column
put_tile:
    pha
    jsr set_rowptr
    pla
    ldy tmp
    sta (ptr),y
    rts

; ---------------------------------------------------------------- data
.segment "RODATA"

palette:
    .byte $0F,$30,$27,$00, $0F,$30,$27,$00, $0F,$30,$27,$00, $0F,$30,$27,$00
    .byte $0F,$30,$27,$00, $0F,$30,$27,$00, $0F,$30,$27,$00, $0F,$30,$27,$00

ROWY_KEY   = 5
ROWY_BIG   = 9
ROWY_NUM   = 12
ROWY_KB    = 15
ROWY_STYLE = 19
ROWY_SOUND = 21

.define ROWPPU $2000+ROWY_KEY*32, $2000+ROWY_BIG*32, $2000+(ROWY_BIG+1)*32, $2000+ROWY_NUM*32, $2000+ROWY_KB*32, $2000+(ROWY_KB+1)*32, $2000+(ROWY_KB+2)*32, $2000+ROWY_STYLE*32, $2000+ROWY_SOUND*32
rowppu_lo: .lobytes ROWPPU
rowppu_hi: .hibytes ROWPPU
.define ROWOFF rowbuf, rowbuf+32, rowbuf+64, rowbuf+96, rowbuf+128, rowbuf+160, rowbuf+192, rowbuf+224, rowbuf+256
rowoff_lo: .lobytes ROWOFF
rowoff_hi: .hibytes ROWOFF

.macro AT row, col
    .byte >($2000 + row*32 + col), <($2000 + row*32 + col)
.endmacro
static_text:
    AT 2, 7
    .byte "GO GAMER CHORD BOX", 0
    AT 24, 3
    .byte "A FLIP   B 7TH   A+B SUS4", 0
    AT 25, 3
    .byte "START KEY   SELECT STYLE", 0
    AT 26, 3
    .byte "HOLD START: OCTAVE/MODE", 0
    AT 27, 3
    .byte "HOLD SELECT: TEMPO/SOUND", 0
    .byte $FF

; d-pad UDLR nibble -> 0 none, 1..8 degree slots
dirtab:
    ;     ----  ---R  --L-  --LR  -D--  -D-R  -DL-  -DLR
    .byte 0,    3,    7,    0,    5,    4,    6,    5
    ;     U---  U--R  U-L-  U-LR  UD--  UD-R  UDL-  UDLR
    .byte 1,    2,    8,    1,    0,    0,    0,    0

; scale steps over two octaves (index d + 2k, up to 12)
mode_major: .byte 0,2,4,5,7,9,11, 12,14,16,17,19,21,23
mode_minor: .byte 0,2,3,5,7,8,10, 12,14,15,17,19,20,22
mode_dor:   .byte 0,2,3,5,7,9,10, 12,14,15,17,19,21,22
mode_mix:   .byte 0,2,4,5,7,9,10, 12,14,16,17,19,21,22
mode_harm:  .byte 0,2,3,5,7,8,11, 12,14,15,17,19,20,23
modes_lo: .lobytes mode_major, mode_minor, mode_dor, mode_mix, mode_harm
modes_hi: .hibytes mode_major, mode_minor, mode_dor, mode_mix, mode_harm
; relative-major offset per mode, for choosing sharps or flats
spell_off: .byte 0, 3, 10, 5, 3
;              C  Db D  Eb E  F  F# G  Ab A  Bb B
flatkey:  .byte 0, 1, 0, 1, 0, 1, 0, 0, 1, 0, 1, 0
sharp_names: .byte "C",0,"C#","D",0,"D#","E",0,"F",0,"F#","G",0,"G#","A",0,"A#","B",0
flat_names:  .byte "C",0,"Db","D",0,"Eb","E",0,"F",0,"Gb","G",0,"Ab","A",0,"Bb","B",0

oct12:    .byte 12, 24, 36, 48, 60, 72      ; 12*(octave+1), octave 0..5
bassbase: .byte 24, 24, 24, 24, 36, 48

; patches: duty (pre-shifted), peak, sustain, frames per decay step
;            SQUARE PULSE THIN  PLUCK BELL
p_duty: .byte $80,  $40,  $00,  $40,  $00
p_peak: .byte 10,   11,   10,   12,   12
p_sust: .byte 8,    6,    8,    0,    2
p_rate: .byte 4,    3,    4,    2,    5

tempo_frames: .byte 12, 10, 9, 8, 7, 6, 5, 4

; keyboard: white keys C D E F G A B
white_pc:    .byte 0, 2, 4, 5, 7, 9, 11
left_black:  .byte $FF, 1, 3, $FF, 6, 8, 10
right_black: .byte 1, 3, $FF, 6, 8, 10, $FF

; strings
s_key:   .byte "KEY ", 0
s_oct:   .byte "OCT ", 0
s_style: .byte "STYLE ", 0
s_bpm:   .byte "BPM ", 0
s_sound: .byte "SOUND ", 0
s_ready: .byte "PRESS THE D-PAD", 0
s_up8:   .byte " 8VA", 0
s_empty: .byte 0

m_major: .byte "MAJOR", 0
m_minor: .byte "MINOR", 0
m_dor:   .byte "DORIAN", 0
m_mix:   .byte "MIXOLYDIAN", 0
m_harm:  .byte "HARM MINOR", 0
mode_lo: .lobytes m_major, m_minor, m_dor, m_mix, m_harm
mode_hi: .hibytes m_major, m_minor, m_dor, m_mix, m_harm

st_block: .byte "BLOCK", 0
st_strum: .byte "STRUM", 0
st_arp:   .byte "ARPEGGIO", 0
st_oom:   .byte "OOM-PAH", 0
style_lo: .lobytes st_block, st_strum, st_arp, st_oom
style_hi: .hibytes st_block, st_strum, st_arp, st_oom

pa_sq:    .byte "SQUARE", 0
pa_pu:    .byte "PULSE", 0
pa_th:    .byte "THIN", 0
pa_pl:    .byte "PLUCK", 0
pa_be:    .byte "BELL", 0
patch_lo: .lobytes pa_sq, pa_pu, pa_th, pa_pl, pa_be
patch_hi: .hibytes pa_sq, pa_pu, pa_th, pa_pl, pa_be

b0: .byte "75", 0
b1: .byte "90", 0
b2: .byte "100", 0
b3: .byte "112", 0
b4: .byte "129", 0
b5: .byte "150", 0
b6: .byte "180", 0
b7: .byte "225", 0
bpm_lo: .lobytes b0, b1, b2, b3, b4, b5, b6, b7
bpm_hi: .hibytes b0, b1, b2, b3, b4, b5, b6, b7

; chord-name suffixes, index quality*4 + sevcode
c_m:     .byte "m", 0
c_7:     .byte "7", 0
c_maj7:  .byte "maj7", 0
c_6:     .byte "6", 0
c_m6:    .byte "m6", 0
c_m7:    .byte "m7", 0
c_mM7:   .byte "mM7", 0
c_dim:   .byte "dim", 0
c_dim7:  .byte "dim7", 0
c_m7b5:  .byte "m7b5", 0
c_aug:   .byte "aug", 0
c_aug7:  .byte "+7", 0
c_augM7: .byte "+M7", 0
c_sus4:  .byte "sus4", 0
.define SUF s_empty, c_6, c_7, c_maj7, c_m, c_m6, c_m7, c_mM7, c_dim, c_dim7, c_m7b5, c_dim7, c_aug, c_aug, c_aug7, c_augM7, c_sus4, c_sus4, c_sus4, c_sus4
suf_lo: .lobytes SUF
suf_hi: .hibytes SUF

; numeral suffixes ("`" is a degree sign, "~" a slashed o in the font)
n_7:    .byte "7", 0
n_M7:   .byte "M7", 0
n_6:    .byte "6", 0
n_o:    .byte "`", 0
n_o7:   .byte "`7", 0
n_h7:   .byte "~7", 0
n_p:    .byte "+", 0
n_p7:   .byte "+7", 0
n_pM7:  .byte "+M7", 0
n_sus:  .byte "sus4", 0
.define NSUF s_empty, n_6, n_7, n_M7, s_empty, n_6, n_7, n_M7, n_o, n_o7, n_h7, n_o7, n_p, n_p, n_p7, n_pM7, n_sus, n_sus, n_sus, n_sus
nsuf_lo: .lobytes NSUF
nsuf_hi: .hibytes NSUF

ru1: .byte "I", 0
ru2: .byte "II", 0
ru3: .byte "III", 0
ru4: .byte "IV", 0
ru5: .byte "V", 0
ru6: .byte "VI", 0
ru7: .byte "VII", 0
rl1: .byte "i", 0
rl2: .byte "ii", 0
rl3: .byte "iii", 0
rl4: .byte "iv", 0
rl5: .byte "v", 0
rl6: .byte "vi", 0
rl7: .byte "vii", 0
romu_lo: .lobytes ru1, ru2, ru3, ru4, ru5, ru6, ru7
romu_hi: .hibytes ru1, ru2, ru3, ru4, ru5, ru6, ru7
roml_lo: .lobytes rl1, rl2, rl3, rl4, rl5, rl6, rl7
roml_hi: .hibytes rl1, rl2, rl3, rl4, rl5, rl6, rl7

.segment "VECTORS"
    .addr nmi, reset, irq

.segment "CHARS"
    .incbin "chr.bin"
