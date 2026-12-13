; ---------------------------------------------------------------------------
; Chord Box - a d-pad chord instrument for the NES sound chip.
; Original code, sounds and drum samples; font8x8 (public domain).
;
; Plain NROM (mapper 0) ROM: runs in any NES emulator. (It started as a
; firmware for the My Arcade Go Gamer handheld, an NES-on-a-chip.)
;
; Controls (d-pad, A, B, Start, Select)
;   D-pad (8 ways)   play the chord on that scale degree
;                    Up I, Up-Right ii, Right iii, Down-Right IV,
;                    Down V, Down-Left vi, Left vii, Up-Left I (octave up)
;   A (hold)         hold + crossfade: the chord rings on after you let go
;                    of the d-pad, and a new chord crossfades in over it,
;                    each note at its own pitch. Let go of A to fade out.
;   B (tap)          drums on / off
;   B (hold)         drum mode, a d-pad cross on screen: up fill, down
;                    drop / back, left / right drum speed
;   Start            open / close the settings: d-pad up/down picks a line,
;                    left/right changes it (sound, arp, glide speed, layer,
;                    drum, tempo, key)
;   Select           loop: press to arm (records from your first chord),
;                    press to stop recording and play, press to stop, press
;                    to play again. Hold to clear.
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

NUM_MODES   = 2
NUM_SLOTS   = 16          ; of each kind the builders make
NUM_STYLES  = 7 + NUM_SLOTS
ST_USER     = 7           ; 7..22: MY ARPs, from the arp builder
ST_CHORD    = 0
ST_UP       = 1
ST_DOWN     = 2
ST_UPDOWN   = 3
ST_RANDOM   = 4
ST_OCTAVES  = 5
ST_GATE     = 6
MENU_ITEMS  = 12
MENU_EXIT   = 11          ; the last line: back to the app menu
G_MAX       = 8           ; garden: tallest plant, in tiles
G_GROUND    = 17          ; the ground line, just above the keys: plants stand on it
NUM_DSPEEDS = 3
B_TAP       = 14          ; frames: a shorter B press is a tap (drums on/off)
NUM_GROUPS  = 10
LONG_PRESS  = 40            ; frames Select must be held to clear the loop
NUM_PATCHES = 12 + NUM_SLOTS
NUM_BUILTIN_PATCHES = 12   ; 12..27: MY SOUNDs, from the sound designer
NUM_GLIDES  = 11
NUM_LAYERS  = 3
FX_VIB      = 1             ; sound effects, per patch (p_fx)
FX_PWM      = 2
FX_UNI      = 4
FX_BLIP     = 8
FX_ZAP      = 16
FX_TREM     = 32
FX_SWELL    = 64
TF          = 12          ; clock ticks per 16th note (48 a beat)
TEMPO_MIN   = 40
TEMPO_MAX   = 240
NUM_DRUMS   = 15 + NUM_SLOTS
NUM_BUILTIN_DRUMS = 15    ; 15..30: MY BEATs, from the drum builder
GQ_SIZE     = 48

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
ROW_LOOP  = 9
NUM_ROWS  = 13
ROW_X1    = 10
ROW_X2    = 11
ROW_X3    = 12

BAR_COL     = 14
MAX_EVENTS  = 128
LS_EMPTY    = 0
LS_ARMED    = 1
LS_REC      = 2
LS_PLAY     = 3
LS_STOP     = 4

KB_COL    = 9

.macro SBS addr            ; append a zero-terminated string
    lda #<addr
    sta ptr
    lda #>addr
    sta ptr+1
    jsr sb_str
.endmacro
.macro SBT tlo, thi, var   ; append table entry [var]
    ldx var
    lda tlo,x
    sta ptr
    lda thi,x
    sta ptr+1
    jsr sb_str
.endmacro

.segment "HEADER"
    .byte "NES", $1A
    .byte 2             ; 2 x 16 KB PRG
    .byte 1             ; 1 x 8 KB CHR
    .byte $12, $00      ; mapper 1 (MMC1), battery-backed save RAM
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
tacc:       .res 1      ; clock: fraction of a tick
tinc:       .res 2      ; ticks per frame, 8.8 (BPM / 75)
nticks:     .res 1
rep_cnt:    .res 1      ; settings: left/right held
.segment "BSS"
p_duty:     .res NUM_PATCHES    ; the sounds, copied to RAM at boot so the
p_peak:     .res NUM_PATCHES    ; sound designer's (in save RAM) join them
p_sust:     .res NUM_PATCHES
p_rate:     .res NUM_PATCHES
p_fx:       .res NUM_PATCHES
song_sel:   .res 1      ; 0 off, 1-4: MY SONG plays the chords bar by bar
song_bar:   .res 1
song_lbp:   .res 1
bass_sel:   .res 1      ; 0 plain, 1-4: MY BASS plays the bass line
vis_mode:   .res 1      ; garden visualizer: just the garden, it plays itself
.segment "ZEROPAGE"
.segment "BSS"
garden_on:  .res 1
ppu_bg:    .res 1      ; $10: background tiles from the second table
g_h:        .res 32     ; garden, per screen column: plant height (tiles)
g_tgt:      .res 32     ; height it is growing to (0 = no plant)
g_seed:     .res 32     ; its look: leaves and twigs
g_kind:     .res 32     ; its flower
g_en:       .res 32     ; growth waiting to happen (from notes played)
g_wilt:     .res 32     ; shrinking back
g_rng:      .res 1
g_quiet:    .res 1      ; frames since the last note
g_scan:     .res 1
g_wscan:    .res 1
g_clock:    .res 1
g_tk:       .res 1      ; ticks into the beat
g_flash:    .res 1      ; beat bloom countdown
g_col:      .res 1
g_lvl:      .res 1
g_sx:       .res 1
g_note:     .res 1
g_tmp:      .res 1
g_tile:     .res 1
gq_n:       .res 1      ; tile writes for the NMI
gq_hi:      .res GQ_SIZE
gq_lo:      .res GQ_SIZE
gq_t:       .res GQ_SIZE
gpal_req:   .res 1      ; NMI: write the garden colours
gpal_g:     .res 1
gpal_f:     .res 1
.segment "ZEROPAGE"
numv:       .res 1
numh:       .res 1
pad:        .res 1
pad_prev:   .res 1
pad_chk:    .res 1
pad_new:    .res 1
cand:       .res 1
cand_cnt:   .res 1
dir:        .res 1
mods:       .res 1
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
oseq:       .res 6      ; the old chord's seq + seqlen during an arp crossfade
lead:       .res 1      ; which pulse plays the arp (0/1); the other echoes
axf:        .res 1      ; arp crossfade running
axf_sub:    .res 1
arpk:       .res 1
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
spellflat:  .res 1
dirty:      .res NUM_ROWS
lit:        .res 12
cur_mods:   .res 1
sel_hold:   .res 1
vage:       .res 2      ; frames since each pulse note started
lfo:        .res 1
plo:        .res 1
phi:        .res 1
dd:         .res 1
fx:         .res 1
mixv:       .res 2      ; per-pulse fade level 0..15
xf_st:      .res 2      ; 0 idle, 1 fading out, 2 fading in
xf_dly:     .res 2
xf_note:    .res 2      ; note each pulse takes at the bottom of its fade
xf_bass:    .res 1
rec_wait:   .res 1      ; frames until recording starts on the beat
rec_drums:  .res 1      ; loop was recorded over the drums
rec_step:   .res 1      ; drum step the loop starts on
rel_slow:   .res 1      ; letting go of A: long release
xf_cnt:     .res 1
glide_on:   .res 1      ; A held
b_mode:     .res 1      ; B held: d-pad plays the drums
drum_scr:   .res 1      ; the drum cross is on screen
b_frames:   .res 1
b_used:     .res 1      ; the d-pad did something in drum mode
drum_last:  .res 1      ; style to come back to when B turns the drums on
drum_spd:   .res 1      ; 0 half, 1 same as the chords, 2 double
beat_pos:   .res 1      ; clock ticks into the bar (192 a bar)
dsub:       .res 1
fill_on:    .res 1
drop_on:    .res 1
fade_now:   .res 1      ; this chord change is a hold-A one (live or from the loop)
a_rel:      .res 1
group:      .res 1      ; d-pad chord group (0 = the key's scale)
glide_spd:  .res 1      ; 0 short 1 medium 2 long
layer_on:   .res 1      ; B held
layer:      .res 1      ; 0 pad 1 drone 2 octave
loop_st:    .res 1
rec_t:      .res 2
press_t:    .res 2
loop_len:   .res 2
loop_pos:   .res 2
ev_n:       .res 1
ev_i:       .res 1
loop_val:   .res 1
cell:       .res 1
cell_cnt:   .res 2
cell_len:   .res 2
drum_pat:   .res 1
drum_step:  .res 1
drum_cnt:   .res 1
hat_vol:    .res 1
hat_rate:   .res 1
hat_cnt:    .res 1
hat_per:    .res 1
clap_n:     .res 1      ; clap: re-hits left
clap_cnt:   .res 1
hat_peak:   .res 1
rng:        .res 1
lastk:      .res 1
menu_on:    .res 1
menu_sel:   .res 1
mi:         .res 1
have_chord: .res 1
sblen:      .res 1
sb:         .res 20

.segment "BSS"
.pushseg
.segment "SCRATCH"       ; (in the save-RAM chip, cleared at reset)
rowbuf:     .res NUM_ROWS * 32
.popseg
ev_tl:      .res MAX_EVENTS
ev_th:      .res MAX_EVENTS
ev_v:       .res MAX_EVENTS

.include "gen.inc"
.include "dpcm.inc"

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
    sta $7000,x             ; scratch in the save-RAM chip
    sta $7100,x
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

    ; default settings
    lda #4
    sta octave
    lda #$A7
    sta rng
    lda #4
    sta glide_spd           ; crossfade over 4 beats (1 bar)
    lda #15
    sta mixv
    sta mixv+1
    lda #ST_UP
    sta style
    lda #112
    sta tempo
    jsr set_tinc
    lda #1
    sta garden_on
    lda #$5A
    sta g_rng
    lda #1
    sta drum_spd            ; drums at the chords' speed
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
    lda #$30
    sta $400C
    lda #$00
    sta $400E
    lda #$08
    sta $400F
    lda #DMC_CENTER
    sta $4011

    jsr sram_check
    jsr load_shared         ; sounds and tempo from the save RAM
    lda #$FF                ; a button still held from EXIT (or power-on)
    sta pad                 ; isn't a new press: no bounce back into an app
    jmp launcher            ; the boot menu (apps.s)

; Chord Box starts here (from the boot menu, rendering off)
cb_start:
    lda #0
    sta menu_on
    jsr draw_static
    jsr garden_draw_all     ; (the ground line)
    lda #$23                ; garden rows 8..17: palette 1
    sta PPUADDR
    lda #$D0
    sta PPUADDR
    ldx #0
:   lda garden_attr,x
    sta PPUDATA
    inx
    cpx #24
    bne :-

    jsr refresh_status
    jsr show_ready
    jsr loop_show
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
    jsr engine_frame
    jmp main

; one frame of music: the clock's ticks, then the per-frame sound
engine_frame:
    lda tacc                ; the music clock: BPM / 75 ticks a frame,
    clc                     ; 12 ticks a 16th note
    adc tinc
    sta tacc
    lda #0
    adc tinc+1
    sta nticks
@tick:
    lda nticks
    beq @frame
    jsr loop_tick
    jsr drum_tick
    jsr arp_tick
    jsr song_tick
    jsr bass_tick
    jsr xf_tick
    inc g_tk                ; a beat: the flowers bloom
    lda g_tk
    cmp #4*TF
    bcc :+
    lda #0
    sta g_tk
    jsr g_beat
:   dec nticks
    jmp @tick
@frame:
    jsr garden_tick
    jsr drum_frame
    jsr env
    jmp audio_out

; tinc = tempo * 256 / 75 = tempo * 3 + tempo * 106 / 256
set_tinc:
    lda tempo
    sta tmp
    lda #106
    sta tmp2
    lda #0
    ldx #8
:   lsr tmp2
    bcc :+
    clc
    adc tmp
:   ror a
    ror tmp3
    dex
    bne :--
    sta tinc
    lda #0
    sta tinc+1
    ldx #3
:   lda tinc
    clc
    adc tempo
    sta tinc
    bcc :+
    inc tinc+1
:   dex
    bne :--
    rts

; ---------------------------------------------------------------- nmi
nmi:
    pha
    txa
    pha
    tya
    pha
    lda #3
    ldx gq_n                ; garden tiles take a row's worth of time
    beq :+
    lda #2
:   sta nmi_budget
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
    jsr q_flush             ; queued tiles (garden, builders)
    lda gpal_req            ; garden colours (stems, flowers)
    beq @pal_done
    lda #0
    sta gpal_req
    lda #$3F
    sta PPUADDR
    lda #$06
    sta PPUADDR
    lda gpal_g
    sta PPUDATA
    lda gpal_f
    sta PPUDATA
    lda #$3F                ; (leave the address off the palette)
    sta PPUADDR
    lda #$00
    sta PPUADDR
@pal_done:
    lda #0
    sta PPUSCROLL
    sta PPUSCROLL
    lda #$80
    ora ppu_bg              ; (the garden draws from the second tile table)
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
    lda drum_scr
    beq @nd
    lda drowppu_hi,x        ; drum mode: the cross on consecutive lines
    sta PPUADDR
    lda drowppu_lo,x
    sta PPUADDR
    jmp :++
@nd:
    lda menu_on
    bne :+
    lda rowppu_hi,x
    sta PPUADDR
    lda rowppu_lo,x
    sta PPUADDR
    jmp :++
:   lda mrowppu_hi,x        ; settings: evenly spaced lines
    sta PPUADDR
    lda mrowppu_lo,x
    sta PPUADDR
:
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
; The drum samples (DPCM) can steal a clock from a controller read and
; drop a bit, which shifts every button: A goes missing, a phantom Start
; opens the menu. So read until two reads in a row agree.
read_pad:
    lda pad
    sta pad_prev
    jsr read_joy
@again:
    lda pad
    sta pad_chk
    jsr read_joy
    lda pad
    cmp pad_chk
    bne @again
    lda pad_prev
    eor #$FF
    and pad
    sta pad_new
    rts

read_joy:
    lda #1
    sta JOY1
    sta pad
    lsr a
    sta JOY1
:   lda JOY1
    and #%00000011
    cmp #1
    rol pad
    bcc :-
    rts

handle_input:
    ; --- A on EXIT (the last settings line): back to the app menu
    lda menu_on
    beq :+
    lda menu_sel
    cmp #MENU_EXIT
    bne :+
    lda pad_new
    and #BTN_A
    beq :+
    jmp exit_app
:   ; --- Start: open / close the settings
    lda pad_new
    and #BTN_START
    beq @sel
    lda menu_on
    beq :+
    jsr menu_close
    jmp @sel
:   jsr menu_open
@sel:
    ; --- Select: the loop. Acts the moment it goes down: record -> play ->
    ; stop -> play. Held down, it clears the loop.
    lda pad_new
    and #BTN_SELECT
    beq :+
    lda #0
    sta sel_hold
    lda rec_t               ; the loop ends where Select went down
    sta press_t
    lda rec_t+1
    sta press_t+1
    jsr loop_tap
    jmp @sel_menu
:   lda pad
    and #BTN_SELECT
    beq @dpad
    lda sel_hold
    cmp #LONG_PRESS
    beq @dpad               ; already cleared
    inc sel_hold
    lda sel_hold
    cmp #LONG_PRESS
    bne @dpad
    jsr loop_clear
@sel_menu:
    lda menu_on
    beq @dpad
    jsr draw_menu
@dpad:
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
    lda #0
    sta rep_cnt
    jsr on_dir
@dir_done:
    lda menu_on             ; settings: hold left / right to keep changing
    beq @norep              ; (tempo: every frame, the rest every 6)
    lda dir
    cmp #3
    beq :+
    cmp #7
    bne @norep
:   inc rep_cnt
    lda rep_cnt
    cmp #20
    bcc @norep
    ldx #19
    lda menu_sel
    cmp #5
    beq :+
    ldx #14
:   stx rep_cnt
    jsr menu_nav
@norep:
    ; --- A = glide, B = layer, while held
    lda menu_on
    bne @r
    lda pad
    and #BTN_A
    cmp glide_on
    beq :+
    sta glide_on
    cmp #0
    bne :+
    jsr a_release
:   lda pad
    and #BTN_B
    cmp b_mode
    beq @bheld
    sta b_mode
    cmp #0
    beq :+
    jmp b_down
:   jmp b_up
@bheld:
    lda b_mode              ; held long enough: show the drum map
    beq @r
    lda b_frames
    cmp #B_TAP
    beq @r
    inc b_frames
    lda b_frames
    cmp #B_TAP
    bne @r
    jmp drum_enter
@r:
    rts

; ---------------------------------------------------------------- B: drum mode
; Tap B to turn the drums on / off (they come back in time with the bar).
; Hold B and the d-pad drives the drums over whatever is going on (a loop,
; held chords), with a d-pad cross on screen: Up plays a fill to the end of
; the bar, Down drops the kick and snare out (again: back in), Left / Right
; set the drum speed.
b_down:
    lda #0
    sta b_frames
    sta b_used
    rts

b_up:
    lda b_used              ; a quick tap: drums on / off
    bne :+
    lda b_frames
    cmp #B_TAP
    bcs :+
    jsr drum_toggle
:   lda b_used              ; the d-pad drummed: let go of any live chord
    beq @screen
    lda #0
    sta dir
    lda gate
    beq @screen
    lda glide_on
    bne @screen
    lda loop_st
    cmp #LS_PLAY
    beq @screen
    lda #0
    sta fade_now
    jsr rec_live
    jsr chord_off
@screen:
    lda drum_scr
    beq @r
    lda #0                  ; back to the play screen
    sta drum_scr
    jsr refresh_status
    jsr loop_show
    lda have_chord
    beq :+
    jsr show_chord
    jmp screen_swap
:   jsr show_ready
    jsr build_keyboard
    jmp screen_swap
@r: jmp refresh_status      ; (a tap: DRUM on the status line)

drum_toggle:
    lda drum_pat
    beq @on
    sta drum_last
    lda #0
    jmp drum_set
@on:
    lda drum_last
    bne :+
    lda #1                  ; never set: rock
:   jmp drum_set

; hold B: Up = fill to the end of the bar (dropped: the fill brings the
; drums back), Down = drop the kick + snare out / bring them back,
; Left / Right = drum speed down / up (half, same, double)
drum_dir:
    lda #1
    sta b_used
    lda drum_scr            ; drumming straight away: show the cross now
    bne :+
    lda #B_TAP
    sta b_frames
    jsr drum_enter
:   lda dir
    cmp #1
    bne :+
    lda drum_pat            ; up: fill
    beq @r
    lda #1
    sta fill_on
    lda drop_on
    beq @r
    lda #0                  ; dropped: come back with the fill
    sta drop_on
    jmp drum_show
:   cmp #5
    bne :+
    lda drop_on             ; down: drop / back
    eor #1
    sta drop_on
    jmp drum_show
:   cmp #7
    bne :+
    lda drum_spd            ; left: slower
    beq @r
    dec drum_spd
    jmp @spd
:   cmp #3
    bne @r
    lda drum_spd            ; right: faster
    cmp #NUM_DSPEEDS-1
    beq @r
    inc drum_spd
@spd:
    jsr drum_phase          ; stay on the bar
    jmp drum_show
@r: rts

; A = new drum style: start it on beat 1 if drums were off, silence if off
drum_set:
    cmp #NUM_BUILTIN_DRUMS  ; my beats come with their own speed
    bcc :+
    pha
    tax
    lda ud_spd-NUM_BUILTIN_DRUMS,x
    sta drum_spd
    pla
:   ldx drum_pat
    sta drum_pat
    cmp #0
    bne :+
    sta hat_vol
    sta fill_on
    lda #$0F
    sta $4015
    rts
:   cpx #0
    bne :+
    jmp drum_phase          ; drums just switched on: in step with the bar
:   rts

; put the drums where they would be in the bar now (beat_pos), so turning
; them on mid-loop lands in time
drum_phase:
    jsr dstep_len
    sta tmp
    lda beat_pos
    ldx #0
:   cmp tmp
    bcc :+
    sbc tmp
    inx
    jmp :-
:   sta tmp2                ; frames into this step
    inx
    txa
    and #15
    sta drum_step
    lda tmp
    sec
    sbc tmp2
    bne :+
    lda #1
:   sta drum_cnt
    rts

; A = frames per drum step at the drum speed (half: 2 x, double: / 2)
dstep_len:
    lda #TF
    ldx drum_spd
    bne :+
    asl a
    rts
:   cpx #2
    bne :+
    lsr a
:   rts

; drum mode screen: the style on the key row and a d-pad map where the
; keyboard was (row 1 = up-left / up / up-right, and so on)
drum_enter:
    lda #1
    sta drum_scr
    jsr drum_show
    jmp screen_swap

drum_show:
    jsr refresh_status
    ldx #ROW_KEY
    jsr row_clear
    jsr sb_reset
    SBS s_drums
    SBT drum_lo, drum_hi, drum_pat
    lda #' '
    jsr sb_char
    lda drum_pat            ; what the drums are doing
    beq @st
    lda drop_on
    bne :+
    SBS dc_on
    jmp @st
:   SBS dc_drop
@st:
    ldx #ROW_KEY
    ldy #2
    jsr row_put
    ldx #0                  ; the cross takes the chord, keyboard and
:   lda dcross,x            ; status rows
    sta rowbuf+ROW_BIG0*32,x
    inx
    cpx #7*32
    bne :-
    jsr sb_reset
    SBS dm_fill
    ldx #ROW_BIG0+1
    ldy #13
    jsr row_put
    jsr sb_reset
    lda drop_on
    bne :+
    SBS dm_drop
    jmp :++
:   SBS dm_back
:   ldx #ROW_BIG0+5
    ldy #13
    jsr row_put
    jsr sb_reset
    SBS dm_slow
    ldx #ROW_BIG0+3
    ldy #2
    jsr row_put
    jsr sb_reset
    SBS dm_fast
    ldx #ROW_BIG0+3
    ldy #22
    jsr row_put
    jsr sb_reset            ; middle: the drum speed
    SBT dcx_lo, dcx_hi, drum_spd
    ldx drum_spd
    lda dcx_col,x
    tay
    ldx #ROW_BIG0+3
    jsr row_put
    ldx #NUM_ROWS-1
:   lda #1
    sta dirty,x
    dex
    bpl :-
    rts

on_dir:
    lda menu_on
    beq :+
    jmp menu_nav            ; settings open: the d-pad drives them
:   lda b_mode
    beq @play
    jmp drum_dir            ; B held: the d-pad plays the drums
@play:
    lda #0
    sta cur_mods
    lda dir
    bne :+
    lda glide_on            ; A held: the chord rings on
    beq :+
    rts
:   jsr rec_live
    lda dir
    bne :+
    lda loop_st             ; let go while a loop plays: the loop comes back
    cmp #LS_PLAY
    bne :+
    lda loop_val
    jmp apply_val
:   lda glide_on
    sta fade_now
    lda dir
    jmp apply_dir

; A held, new chord: a crossfade. Pulse 2 fades out from the old chord,
; takes its note in the new one while silent and fades in; once it is half
; up, pulse 1 does the same (the bass changes with it). The old and new
; notes overlap and nothing ever slides in pitch. Arps just change chord.
fade_to:                    ; A = 1..8
    sec
    sbc #1
    sta degree
    lda #0
    sta rel_slow
    lda style
    bne :+
    jmp @plain
:   cmp #ST_GATE
    beq @now
    jsr layer_ok
    bne @now
    ; arp: the old chord's arp keeps going on the lead pulse and fades out
    ; while the new chord's arp, in step with it, fades in on the other
    ; pulse; then the other pulse becomes the lead.
    lda axf
    beq :+
    jsr axf_done            ; one already running: the newer chord is now the old
:   ldx #5
:   lda seq,x
    sta oseq,x
    dex
    bpl :-
    jsr compute_chord
    jsr chord_retune
    lda #1
    sta axf
    sta axf_sub
    ldx lead
    lda #3
    sta xf_st,x
    lda #0
    sta xf_dly,x
    txa
    eor #1
    tax
    lda #0
    sta mixv,x
    sta xf_dly,x
    lda #2
    sta xf_st,x
    jmp show_chord
@now:
    jsr compute_chord
    jsr chord_retune        ; gate / layer: just change chord
    jmp show_chord
@plain:
    jsr compute_chord
    lda bv1
    sta xf_note
    lda bv2
    sta xf_note+1
    lda bassm
    sta xf_bass
    lda #1
    sta xf_st
    sta xf_st+1
    lda #0
    sta xf_dly+1
    lda #23                 ; steps: pulse 1 starts once pulse 2 is half back up
    sta xf_dly
    jmp show_chord

; A let go: with nothing on the d-pad, the held chord fades away
a_release:
    lda dir
    bne @r
    lda gate
    beq @r
    lda #1
    sta a_rel
    jsr rec_live
    lda #0
    sta a_rel
    lda loop_st
    cmp #LS_PLAY
    bne :+
    lda loop_val
    jmp apply_val
:   lda #1
    sta rel_slow
    jmp chord_off
@r: rts

; per frame: run the fades
; A crossfade is XF_STEPS steps long, spread over the XFADE (A) number
; of beats: xf_inc (8.8 steps per clock tick, from tools/gen.py) is added
; up each tick and the whole steps are run, so it follows the tempo.
xf_tick:
    ldx glide_spd
    lda xf_cnt              ; (fraction)
    clc
    adc xf_inc_lo,x
    sta xf_cnt
    lda #0
    adc xf_inc_hi,x
    beq @r
    sta tmp3
:   jsr xf_step
    dec tmp3
    bne :-
@r: rts

xf_step:
    lda axf                 ; an arp crossfade is 15 steps, not 55: stretch it
    beq :+
    dec axf_sub
    beq @slow
    rts
@slow:
    lda #4
    sta axf_sub
:   ldx #0
@l:
    lda xf_st,x
    beq @n
    lda xf_dly,x
    beq :+
    dec xf_dly,x
    jmp @n
:   lda xf_st,x
    cmp #3
    bne :+
    lda mixv,x              ; old arp fading out
    beq @hand
    dec mixv,x
    jmp @n
@hand:
    txa
    pha
    jsr axf_done
    pla
    tax
    jmp @n
:   cmp #1
    bne @in
    lda mixv,x              ; fading out
    beq @swap
    dec mixv,x
    jmp @n
@swap:                      ; silent: take the new note
    lda xf_note,x
    sta vnote,x
    cpx #0
    bne :+
    lda xf_bass
    jsr tri_on
    ldx #0
:   lda #2
    sta xf_st,x
    jmp @n
@in:
    lda mixv,x
    cmp #15
    bcc :+
    lda #0
    sta xf_st,x
    jmp @n
:   inc mixv,x
@n: inx
    cpx #2
    bne @l
    rts

; X = the other pulse. Keeps A.
other_x:
    pha
    txa
    eor #1
    tax
    pla
    rts

; swap the current chord's seq with the old one's
seq_swap:
    ldx #5
:   lda seq,x
    ldy oseq,x
    sta oseq,x
    tya
    sta seq,x
    dex
    bpl :-
    rts

; arp crossfade over: the new chord's pulse leads, the old one comes back
; in as its echo
axf_done:
    lda #0
    sta axf
    ldx lead
    lda #2
    sta xf_st,x
    txa
    eor #1
    sta lead
    tax
    lda #15
    sta mixv,x
    lda #0
    sta xf_st,x
    rts

; ---------------------------------------------------------------- settings menu
menu_open:
    lda #1
    sta menu_on
    lda dir                 ; let go of a chord you were holding
    beq @d
    lda loop_st
    cmp #LS_PLAY
    beq @d
    lda #0
    sta dir
    sta cur_mods
    jsr rec_live
    jsr chord_off
@d: jsr draw_menu
    jmp screen_swap

menu_close:
    lda #0
    sta menu_on
    ldx #ROW_X1             ; (the menu's extra lines)
    jsr row_clear
    ldx #ROW_X2
    jsr row_clear
    ldx #ROW_X3
    jsr row_clear
    jsr refresh_status
    jsr loop_show
    lda have_chord
    beq :+
    jsr show_chord
    jmp screen_swap
:   jsr show_ready
    jsr build_keyboard
    jmp screen_swap

; The menu and the play screen put the rows at different heights: redraw
; the whole screen in one go (one blank frame).
screen_swap:
    jsr wait_nmi
    lda #0
    sta PPUMASK
    lda PPUSTATUS
    lda #$20                ; clear rows 3..28
    sta PPUADDR
    lda #$60
    sta PPUADDR
    lda #0
    ldx #13
@c: ldy #64
:   sta PPUDATA
    dey
    bne :-
    dex
    bne @c
    lda #0                  ; (no stale garden tiles on the new screen)
    sta gq_n
    jsr flush_all
    jsr garden_draw_all
    lda #0
    sta PPUSCROLL
    sta PPUSCROLL
    lda #$80
    ora ppu_bg              ; (the garden draws from the second tile table)
    sta PPUCTRL
    lda #%00001010
    sta PPUMASK
    rts

; up/down pick a line, left/right change it
menu_nav:
    lda dir
    cmp #1
    bne :+
    dec menu_sel
    bpl @draw
    lda #MENU_ITEMS-1
    sta menu_sel
    jmp @draw
:   cmp #5
    bne :+
    inc menu_sel
    lda menu_sel
    cmp #MENU_ITEMS
    bcc @draw
    lda #0
    sta menu_sel
    jmp @draw
:   cmp #3
    bne :+
    lda #1
    jmp @change
:   cmp #7
    bne @x
    lda #$FF
@change:
    sta tmp4
    jsr menu_change
    lda gate                ; re-voice whatever is sounding
    beq @draw
    jsr compute_chord
    jsr chord_retune
@draw:
    jmp draw_menu
@x:
    rts

; tmp4 = +1 or -1
menu_change:
    lda menu_sel
    cmp #MENU_EXIT
    bne :+
    jmp exit_app            ; (left/right on EXIT leaves too)
:   cmp #9
    bne :+
    lda song_sel            ; song: off, MY SONGs
    ldx #NUM_SLOTS+1
    jsr wrap_add
    jmp song_set
:   cmp #10
    bne :+
    lda bass_sel            ; bass: plain, MY BASSes
    ldx #NUM_SLOTS+1
    jsr wrap_add
    sta bass_sel
    rts
:   cmp #8
    bne :+
    lda garden_on           ; garden on / off
    eor #1
    sta garden_on
    jmp garden_clear
:   lda menu_sel
    bne @not_sound
    lda patch
    ldx #NUM_PATCHES
    jsr wrap_add
    sta patch
    rts
@not_sound:
    cmp #1
    bne @not_arp
    lda style
    ldx #NUM_STYLES
    jsr wrap_add
    sta style
    rts
@not_arp:
    cmp #2
    bne @not_glide
    lda glide_spd
    ldx #NUM_GLIDES
    jsr wrap_add
    sta glide_spd
    rts
@not_glide:
    cmp #3
    bne @not_beat
    lda drum_pat
    ldx #NUM_DRUMS
    jsr wrap_add
    jmp drum_set
@not_beat:
    cmp #4
    bne @not_dspd
    lda drum_spd
    clc
    adc tmp4
    bmi :+
    cmp #NUM_DSPEEDS
    bcs :+
    sta drum_spd
    jsr drum_phase          ; stay on the bar
:   rts
@not_dspd:
    sec                     ; the rest are one line further down
    sbc #1
    cmp #4
    bne @not_tempo
    lda tempo               ; 40..240 BPM in 1s
    clc
    adc tmp4
    cmp #TEMPO_MIN
    bcc :+
    cmp #TEMPO_MAX+1
    bcs :+
    sta tempo
    sta sv_tempo            ; (every app shares the tempo)
    jmp set_tinc
:   rts
@not_tempo:
    cmp #5
    beq :+
    lda group
    ldx #NUM_GROUPS
    jsr wrap_add
    sta group
    rts
:   lda key                 ; C major, C minor, Db major, ... B minor
    asl a
    ora mode
    ldx #24
    jsr wrap_add
    lsr a
    sta key
    lda #0
    rol a
    sta mode
    rts

; A = value, tmp4 = +1/-1, X = count -> A = (value + step) wrapped into 0..X-1
wrap_add:
    stx tmp
    clc
    adc tmp4
    bpl :+
    lda tmp
    sec
    sbc #1
    rts
:   cmp tmp
    bcc :+
    lda #0
:   rts

draw_menu:
    ldx #NUM_ROWS-1
:   lda #1
    sta dirty,x
    jsr row_clear
    dex
    bpl :-
    ldx #ROW_KEY
    jsr row_clear
    ldx #ROW_BIG0
    jsr row_clear
    ldx #ROW_LOOP
    jsr row_clear
    jsr sb_reset
    SBS s_settings
    ldx #ROW_KEY
    ldy #2
    jsr row_put
    lda #0
    sta mi
@item:
    ldx mi
    lda menu_rows,x
    tax
    jsr row_clear
    jsr sb_reset
    lda #' '
    ldx mi
    cpx menu_sel
    bne :+
    lda #'>'
:   jsr sb_char
    lda #' '
    jsr sb_char
    ldx mi
    lda mlabel_lo,x
    sta ptr
    lda mlabel_hi,x
    sta ptr+1
    jsr sb_str
    ldx mi
    lda menu_rows,x
    tax
    ldy #3
    jsr row_put
    jsr sb_reset
    jsr menu_value
    ldx mi
    lda menu_rows,x
    tax
    ldy #17
    jsr row_put
    inc mi
    lda mi
    cmp #MENU_ITEMS
    bne @item
    rts

; value text for line `mi` -> string builder
menu_value:
    lda mi
    cmp #MENU_EXIT
    bne :+
    SBS s_exit_hint
    rts
:   cmp #9
    bne :+
    SBT song_lo, song_hi, song_sel
    rts
:   cmp #10
    bne :+
    SBT bass_lo, bass_hi, bass_sel
    rts
:   cmp #8
    bne :+
    SBT onoff_lo, onoff_hi, garden_on
    rts
:   lda mi
    bne :+
    SBT patch_lo, patch_hi, patch
    rts
:   cmp #1
    bne :+
    SBT style_lo, style_hi, style
    rts
:   cmp #2
    bne :+
    SBT glide_lo, glide_hi, glide_spd
    rts
:   cmp #3
    bne :+
    SBT drum_lo, drum_hi, drum_pat
    rts
:   cmp #4
    bne :+
    SBT dspd_lo, dspd_hi, drum_spd
    rts
:   cmp #5
    bne :+
    lda tempo
    jsr sb_num
    SBS s_bpm
    rts
:   cmp #6
    bne :+
    jsr calc_spell
    lda key
    jsr sb_note
    lda #' '
    jsr sb_char
    SBT mode_lo, mode_hi, mode
    rts
:   SBT grp_lo, grp_hi, group
    rts

; A = 0 (release) or 1..8, cur_mods set
apply_dir:
    cmp #0
    bne :+
    ldx glide_on            ; A held: let it ring
    bne @r
    ldx fade_now            ; a recorded let-go of A: fade out slowly
    beq @off
    ldx #1
    stx rel_slow
@off:
    jmp chord_off
:   ldx fade_now            ; A held over a sounding chord: fade into the new one
    beq :+
    ldx gate
    beq :+
    jmp fade_to
:   sec
    sbc #1
    sta degree
    jsr compute_chord
    jsr chord_on
    jmp show_chord
@r: rts

; A = recorded state byte: low nibble dir, bit 5 = recorded while A was
; held (so the loop plays its crossfades and slow fade-outs too)
apply_val:
    pha
    and #$20
    sta fade_now
    lda glide_on            ; or A held live over the loop
    ora fade_now
    sta fade_now
    pla
    and #$0F
    jmp apply_dir

; ---------------------------------------------------------------- looper
; Start tap: empty -> armed -> (first chord starts recording) -> tap ends the
; recording and plays it -> tap stops -> tap plays again. Clear is in the settings.
loop_tap:
    lda loop_st
    cmp #LS_EMPTY
    bne @not_empty
    lda drum_pat
    bne @beat
    lda #0                  ; no drums: the clock starts with your first chord
    sta rec_drums
    lda #LS_ARMED
    sta loop_st
    jsr loop_show
    lda dir                 ; a chord already held is the first thing recorded
    beq :+
    jsr rec_live
:   rts
@beat:
    ; drums on: the loop starts on a beat. Just after one, it counts from
    ; that beat; otherwise it starts on the next one (at most half a beat
    ; away). The drums carry on untouched.
    lda #1
    sta rec_drums
    lda #TF
    sta tmp                 ; f
    asl a
    asl a
    sta tmp3                ; a beat
    lda beat_pos            ; time since the last beat
    ldy #0
:   cmp tmp3
    bcc :+
    sbc tmp3
    iny
    jmp :-
:   sta tmp2
    tya
    asl a
    asl a
    sta rec_step            ; this beat's first 16th
    lda tmp
    asl a                   ; half a beat = 2 f
    cmp tmp2
    bcc @next
    jsr rec_begin           ; just past the beat: start there
    lda tmp2
    sta rec_t
    jmp @held
@next:
    lda tmp3                ; start on the next beat
    sec
    sbc tmp2
    sta rec_wait
    lda rec_step
    clc
    adc #4
    and #15
    sta rec_step
    lda #LS_ARMED
    sta loop_st
    jmp loop_show
@held:
    jsr loop_show
    lda dir
    beq :+
    jsr rec_live
:   rts
@not_empty:
    cmp #LS_ARMED
    bne :+
    lda #LS_EMPTY           ; nothing played yet: cancel
    sta loop_st
    jmp loop_show
:   cmp #LS_REC
    bne :+
    jmp loop_finish
:   cmp #LS_PLAY
    bne :+
    lda #LS_STOP
    sta loop_st
    lda dir
    bne @show
    jsr chord_off
@show:
    jmp loop_show
:   ; stopped -> play from the top, drums on the step the loop began on
    lda #0
    sta loop_pos
    sta loop_pos+1
    jsr drum_sync
    lda rec_drums
    beq @top
    lda #TF               ; bar clock back to where the loop began
    sta tmp
    lda #0
    ldy rec_step
:   cpy #0
    beq :+
    clc
    adc tmp
    dey
    jmp :-
:   sta beat_pos
    jsr drum_phase
@top:
    jmp loop_play_at

; start recording now
rec_begin:
    lda #LS_REC
    sta loop_st
    lda #0
    sta rec_t
    sta rec_t+1
    sta ev_n
    rts

loop_clear:
    lda #LS_EMPTY
    sta loop_st
    lda #0
    sta ev_n
    lda dir
    bne :+
    jsr chord_off
:   jmp loop_show

; records the live chord state while recording (an armed loop starts on
; the first chord)
rec_live:
    lda loop_st
    cmp #LS_ARMED
    bne @rec
    lda rec_drums           ; drums: recording starts on the beat, not here
    bne @r
    lda dir
    beq @r
    jsr rec_begin
    jsr loop_show
@rec:
    lda loop_st
    cmp #LS_REC
    bne @r
    ldx ev_n
    cpx #MAX_EVENTS
    bcs @full
    jsr snap16              ; on the 16th-note grid
    ldx ev_n
    lda ptr2
    sta ev_tl,x
    lda ptr2+1
    sta ev_th,x
    lda glide_on            ; remember hold-A changes
    ora a_rel
    beq :+
    lda #$20
:   ora dir
    sta ev_v,x
    inc ev_n
@r:
    rts
@full:
    lda rec_t
    sta press_t
    lda rec_t+1
    sta press_t+1
    jmp loop_finish

; ptr2 = rec_t rounded to the nearest 16th note at the current tempo
snap16:
    lda #TF
    sta tmp
    lsr a
    sta tmp3                ; half a 16th
    lda rec_t
    sta ptr
    lda rec_t+1
    sta ptr+1
    lda #0
    sta ptr2
    sta ptr2+1
@l:
    lda ptr+1
    bne @sub
    lda ptr
    cmp tmp
    bcc @rem
@sub:
    lda ptr
    sec
    sbc tmp
    sta ptr
    lda ptr+1
    sbc #0
    sta ptr+1
    jsr @add
    jmp @l
@rem:
    lda ptr
    cmp tmp3
    bcc @d
@add:
    lda ptr2
    clc
    adc tmp
    sta ptr2
    bcc @d
    inc ptr2+1
@d: rts

; end recording at press_t and start playing
loop_finish:
    lda ev_n
    bne :+
    lda #LS_EMPTY
    sta loop_st
    jmp loop_show
:   lda press_t
    sta loop_len
    lda press_t+1
    sta loop_len+1
    ora loop_len
    bne :+
    lda #1
    sta loop_len
:   jsr quantise_loop
    ; progress cell length = len / 16 (at least 1)
    lda loop_len+1
    sta cell_len+1
    lda loop_len
    ldx #4
:   lsr cell_len+1
    ror a
    dex
    bne :-
    sta cell_len
    ora cell_len+1
    bne :+
    lda #1
    sta cell_len
:   lda press_t             ; play on from wherever the press lands in the
    sta loop_pos            ; (snapped) loop, so nothing stops or jumps
    lda press_t+1
    sta loop_pos+1
@mod:
    lda loop_pos
    cmp loop_len
    lda loop_pos+1
    sbc loop_len+1
    bcc @play
    lda loop_pos
    sec
    sbc loop_len
    sta loop_pos
    lda loop_pos+1
    sbc loop_len+1
    sta loop_pos+1
    jmp @mod
@play:
    jsr loop_play_at
    lda dir                 ; pressed just after the loop's end, with nothing
    bne @r                  ; sounding: bring in the chord it is on now
    lda gate
    bne @r
    lda loop_val
    and #$0F
    beq @r
    lda loop_val
    jmp apply_val
@r: rts

; play the loop from loop_pos: find the next event, the chord in force and
; the progress bar cell
loop_play_at:
    lda #LS_PLAY
    sta loop_st
    ldx #0
    stx loop_val
@ev:
    cpx ev_n
    bcs @evd
    lda ev_tl,x
    cmp loop_pos
    lda ev_th,x
    sbc loop_pos+1
    bcs @evd                ; event at or after loop_pos: next to play
    lda ev_v,x
    sta loop_val
    inx
    bne @ev
@evd:
    stx ev_i
    lda loop_pos            ; cell = loop_pos / cell_len
    sta tmp
    lda loop_pos+1
    sta tmp2
    lda #0
    sta cell
@c:
    lda tmp
    cmp cell_len
    lda tmp2
    sbc cell_len+1
    bcc @cd
    lda tmp
    sec
    sbc cell_len
    sta tmp
    lda tmp2
    sbc cell_len+1
    sta tmp2
    lda cell
    cmp #15
    bcs @cd
    inc cell
    jmp @c
@cd:
    lda cell_len            ; (the current cell restarts: close enough)
    sta cell_cnt
    lda cell_len+1
    sta cell_cnt+1
    jmp loop_show

; once per frame
loop_tick:
    lda loop_st
    cmp #LS_ARMED           ; waiting for the beat to start recording
    bne @nw
    lda rec_wait
    beq @r
    dec rec_wait
    bne @r
    jsr rec_begin
    jsr loop_show
    lda dir
    beq @r
    jmp rec_live
@nw:
    cmp #LS_REC
    bne :+
    inc rec_t
    bne @r
    inc rec_t+1
@r:
    rts
:   cmp #LS_PLAY
    bne @r
@ev:
    ldx ev_i
    cpx ev_n
    bcs @adv
    lda ev_tl,x
    cmp loop_pos
    bne @adv
    lda ev_th,x
    cmp loop_pos+1
    bne @adv
    lda ev_v,x
    sta loop_val
    inc ev_i
    lda dir                 ; live playing wins over the loop
    bne @ev
    lda loop_val
    jsr apply_val
    jmp @ev
@adv:
    inc loop_pos
    bne :+
    inc loop_pos+1
:   lda loop_pos
    cmp loop_len
    bne @cell
    lda loop_pos+1
    cmp loop_len+1
    bne @cell
    lda rec_drums           ; wrap: a loop made over the drums is already
    bne :+                  ; in time with them; otherwise lock them to it
    jsr drum_sync
:
    lda #0
    sta loop_pos
    sta loop_pos+1
    sta ev_i
    sta cell
    lda cell_len
    sta cell_cnt
    lda cell_len+1
    sta cell_cnt+1
    jmp draw_bar
@cell:
    lda cell_cnt
    bne :+
    dec cell_cnt+1
:   dec cell_cnt
    lda cell_cnt
    ora cell_cnt+1
    bne @done
    lda cell_len
    sta cell_cnt
    lda cell_len+1
    sta cell_cnt+1
    lda cell
    cmp #15
    bcs @done
    inc cell
    jmp draw_bar
@done:
    rts

loop_show:
    lda menu_on
    ora vis_mode
    beq :+
    rts
:
    ldx #ROW_LOOP
    jsr row_clear
    jsr sb_reset
    ldx loop_st
    lda ls_lo,x
    sta ptr
    lda ls_hi,x
    sta ptr+1
    jsr sb_str
    ldx #ROW_LOOP
    ldy #2
    jsr row_put
    lda #1
    sta dirty+ROW_LOOP
    lda loop_st
    cmp #LS_PLAY
    beq draw_bar
    cmp #LS_STOP
    beq draw_bar
    rts

; 16-cell progress bar, filled up to `cell`
draw_bar:
    lda menu_on
    beq :+
    rts
:
    ldx #ROW_LOOP
    jsr set_rowptr
    ldx #0
    ldy #BAR_COL
@l:
    lda #('}' - $20)
    cpx cell
    beq :+
    bcs @put
:   lda #('{' - $20)
@put:
    sta (ptr),y
    iny
    inx
    cpx #16
    bne @l
    lda #1
    sta dirty+ROW_LOOP
    rts

; ---------------------------------------------------------------- theory
; Builds the chord for `degree` in key/mode/octave with the A/B modifiers.
compute_chord:
    lda #0                  ; plain triads: A/B are glide and layer now
    sta cur_mods
    lda group
    beq @scale
    ; chord group: each direction is a set chord, relative to the key
    asl a
    asl a
    asl a
    ora degree
    tax
    lda grp_root,x
    sta rootoff
    lda grp_q,x
    and #$0F
    sta quality
    tay
    lda q_iv3,y
    sta iv3
    lda q_iv5,y
    sta iv5
    lda grp_q,x
    lsr a
    lsr a
    lsr a
    lsr a
    sta sevcode
    tay
    lda s_iv7,y
    sta iv7
    lda #0
    cpy #0
    beq :+
    lda #1
:   sta has7
    jmp @notes
@scale:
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
    lda cur_mods
    and #BTN_B
    beq :+
    lda #1                  ; B: add the 7th
    sta has7
:   lda cur_mods
    and #BTN_A
    beq @qual
    lda iv3                 ; A: flip major <-> minor, perfect fifth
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

@notes:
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
:   stx seqlen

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
    lda #0                  ; cancel any fade
    sta xf_st
    sta xf_st+1
    sta lead
    sta axf
    sta rel_slow
    lda #15
    sta mixv
    sta mixv+1
    lda #1
    sta gate
    sta have_chord
    sta stepcnt
    lda #0
    sta stepi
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
    jsr layer_start
    lda bassm
    jmp tri_on

; pulse 2 as the layer voice: only under an arp (not gate), while B is held
layer_ok:                   ; Z clear = layer can sound
    lda layer_on
    beq @no
    lda style
    beq @no
    cmp #ST_GATE
    beq @no
    lda have_chord
    rts
@no:
    lda #0
    rts

layer_start:
    jsr layer_ok
    beq layer_stop
    lda #0                  ; the layer is pulse 2: the arp goes back to pulse 1
    sta lead
    sta axf
    lda #15
    sta mixv
    sta mixv+1
    lda #0
    sta xf_st
    sta xf_st+1
    jsr layer_note
    ldx #1
    jmp pulse_trig

layer_stop:
    lda style
    beq :+                  ; plain chord: pulse 2 belongs to the chord
    cmp #ST_GATE
    beq :+
    ldx #1
    jmp pulse_release
:   rts

; A = the layer's note: PAD the chord's middle note, DRONE the key's root,
; OCTAVE the chord root an octave over the arp
layer_note:
    lda layer
    bne :+
    lda bv1
    rts
:   cmp #1
    bne :+
    lda key
    clc
    adc #60
    rts
:   lda rootm
    clc
    adc #12
    cmp #96
    bcc :+
    sbc #12
:   rts

; A/B pressed while holding: glide the sounding notes to the new chord
chord_retune:
    lda style
    bne @steps          ; arps pick up the new notes on their next step
    lda bv1
    sta vnote
    lda bv2
    sta vnote+1
    lda bassm
    jmp tri_on
@steps:
    jsr layer_ok            ; the layer glides to the new chord
    beq :+
    jsr layer_note
    sta vnote+1
:   lda bassm
    jmp tri_on

chord_off:
    lda #0
    sta gate
    ldx #0
    jsr pulse_release
    jsr layer_ok            ; the layer keeps sounding while B is held
    bne :+
    ldx #1
    jsr pulse_release
:   lda rel_slow            ; slow release: the bass stops with the pulses
    bne :+
    jmp tri_off
:   rts

; X = channel, A = note
pulse_trig:
    sta vnote,x
    jsr garden_note         ; (keeps X)
    ldy patch
    lda p_peak,y
    sta vvol,x
    lda p_rate,y
    sta vdcnt,x
    lda #1
    sta vgate,x
    lda #0
    sta vage,x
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

; per clock tick: arpeggiator steps (env runs the envelopes each frame)
arp_tick:
    lda gate
    bne :+
    rts
:   lda style
    bne :+
    rts                 ; plain chord: nothing to sequence
:   dec stepcnt
    beq :+
    rts
:   jsr arp_step_len      ; next step in one 16th (my arps: their speed)...
    sta stepcnt
    cmp #TF
    bne :+
    lda drum_pat            ; ...or on the drum grid when drums run
    beq :+
    lda drum_spd
    cmp #1
    bne :+
    lda drum_cnt
    sta stepcnt
:   lda style
    cmp #ST_GATE
    bne :+
    jmp @gate
:   ; one arp line on the lead pulse, echoed a step late on the other
    jsr arp_k
    sta arpk
    cmp #$FF
    bne :+
    ldx lead                ; a rest
    jsr pulse_release
    jmp @advance
:   jsr tone
    pha
    lda axf
    beq @one
    pla                     ; crossfade: the new chord's arp on the other
    ldx lead                ; pulse, the old chord's on the lead, in step
    jsr other_x
    jsr pulse_trig
    jsr seq_swap
    lda arpk
    jsr tone
    pha
    jsr seq_swap
    pla
    ldx lead
    jsr pulse_trig
    jmp @advance
@one:
    jsr layer_ok
    beq :+
    jmp @solo
:   ldy patch
    lda p_fx,y
    and #FX_UNI
    beq :+
    pla                     ; unison sounds: both pulses together, detuned
    pha
    ldx lead
    jsr other_x
    jsr pulse_trig
    jmp :++
:   lda echo
    beq :+
    ldx lead
    lda vnote,x
    jsr other_x
    jsr pulse_trig
:   lda #1
    sta echo
@solo:
    pla
    ldx lead
    jsr pulse_trig
    jmp @advance


@gate:                      ; rhythmic chord stabs
    lda stepi
    and #7
    tax
    lda bitmask,x
    sta tmp
    lda stepi
    lsr a
    lsr a
    lsr a
    tax
    lda gate_pattern,x
    and tmp
    beq @rest
    ldx #0
    lda bv1
    jsr pulse_trig
    ldx #1
    lda bv2
    jsr pulse_trig
    jmp @advance
@rest:
    ldx #0
    jsr pulse_release
    ldx #1
    jsr pulse_release

@advance:
    jsr arp_period
    sta tmp
    inc stepi
    lda stepi
    cmp tmp
    bcc :+
    lda #0
    sta stepi
:   rts

; A = clock ticks per arp step: a 16th, or my arp's own speed
arp_step_len:
    lda style
    cmp #ST_USER
    bcc :+
    sbc #ST_USER
    tax
    ldy ua_spd,x
    lda spd_ticks,y
    rts
:   lda #TF
    rts

; A = steps in one cycle of the current arp (n = notes in the chord)
arp_period:
    ldx style
    cpx #ST_USER
    bcc :+
    lda ua_len-ST_USER,x    ; my arps: their own length
    rts
:   lda seqlen
    cpx #ST_UP
    beq @n1
    cpx #ST_DOWN
    beq @n1
    cpx #ST_RANDOM
    beq @sixteen
    cpx #ST_GATE
    beq @sixteen
    asl a                   ; up-down, octaves: 2n
    rts
@n1:
    clc
    adc #1
    rts
@sixteen:
    lda #16
    rts

; A = which chord tone to play this step (0 = root, n = root an octave up)
arp_k:
    lda style
    cmp #ST_USER
    bcc :+
    sbc #ST_USER            ; my arps: this step from the save RAM
    asl a
    asl a
    asl a
    asl a
    sta tmp
    lda stepi
    and #15
    ora tmp
    tax
    lda ua_steps,x
    sec
    sbc #1                  ; (0, a rest, comes back as $FF)
    rts
:   cmp #ST_UP
    beq @up
    cmp #ST_DOWN
    beq @down
    cmp #ST_UPDOWN
    beq @updown
    cmp #ST_RANDOM
    beq @random
    ; octaves: each tone, then the same tone an octave up
    lda stepi
    lsr a
    sta tmp
    lda stepi
    and #1
    beq :+
    lda seqlen
:   clc
    adc tmp
    rts
@up:
    lda stepi
    rts
@down:
    lda seqlen
    sec
    sbc stepi
    rts
@updown:
    lda stepi
    cmp seqlen
    bcc @r
    beq @r
    lda seqlen
    asl a
    sec
    sbc stepi
@r:
    rts
@random:
    lda seqlen
    clc
    adc #1
    sta tmp             ; n + 1 choices
@again:
    lda rng
    asl a
    bcc :+
    eor #$1D
:   sta rng
@mod:
    cmp tmp
    bcc :+
    sbc tmp
    jmp @mod
:   cmp lastk
    beq @again          ; never the same note twice in a row
    sta lastk
    rts

; A = k -> note: chord tone (k mod n) raised by (k div n) octaves
tone:
    ldx #0
@l:
    cmp seqlen
    bcc @d
    sec
    sbc seqlen
    inx
    jmp @l
@d:
    tay
    lda seq,y
@o:
    cpx #0
    beq @top
    clc
    adc #12
    dex
    jmp @o
@top:
    cmp #106            ; keep inside the pitch table
    bcc :+
    sbc #12
    jmp @top
:   rts

env:
    inc lfo
    lda rel_slow            ; slow release over: bass off
    beq :+
    lda gate
    bne :+
    lda vvol
    ora vvol+1
    bne :+
    sta rel_slow
    jsr tri_off
:   ldx #0
@el:
    inc vage,x
    bne :+
    dec vage,x              ; stays at 255
:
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
    lda rel_slow
    beq :+
    lda lfo
    and #3
    bne @en
:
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
    cmp #ST_GATE
    bne :+
    lda #0
    sta tmp
    lda #2
    sta tmp2
:   cpx #1                  ; the layer holds up
    bne @r
    jsr layer_ok
    beq @r
    lda tmp
    cmp #8
    bcs @r
    lda #8
    sta tmp
@r: lda glide_on             ; A held: chords ring on
    beq :+
    lda tmp
    cmp #8
    bcs :+
    lda #8
    sta tmp
:   rts

; write the APU registers from the voice state, with the sound's effects
audio_out:
    ldy patch
    lda p_fx,y
    sta fx
    ldx #0
    stx tmp3            ; register offset 0 / 4
@ch:
    ; --- pitch: note plus the attack effects (blip / zap)
    ldy vage,x
    lda #0
    sta tmp4
    lda fx
    and #FX_BLIP
    beq :+
    cpy #3
    bcs :+
    lda #12             ; blip: first 3 frames an octave up
    sta tmp4
:   lda fx
    and #FX_ZAP
    beq :+
    cpy #8
    bcs :+
    lda zapoff,y        ; zap: falls 2 octaves into the note
    sta tmp4
:   lda vnote,x
    clc
    adc tmp4
    cmp #128
    bcc :+
    lda vnote,x
:   sec
    sbc #24
    tay
    lda per_lo,y
    sta plo
    lda per_hi,y
    sta phi
    ; --- vibrato, after the note has sounded for a moment
    lda fx
    and #FX_VIB
    beq @novib
    lda vage,x
    cmp #10
    bcc @novib
    ldy #6
    jsr pshift          ; dd = period / 64
    lda lfo
    lsr a
    and #7
    tay
    lda vibmag,y
    beq @novib
    cmp #2
    bne :+
    asl dd
:   cpy #4
    bcs @vsub
    lda plo
    clc
    adc dd
    sta plo
    bcc @novib
    inc phi
    jmp @novib
@vsub:
    lda plo
    sec
    sbc dd
    sta plo
    bcs @novib
    dec phi
@novib:
    ; --- unison: pulse 2 sits a few cents flat of pulse 1
    lda fx
    and #FX_UNI
    beq @nodet
    cpx #1
    bne @nodet
    ldy #7
    jsr pshift
    lda plo
    sec                 ; +1 extra
    adc dd
    sta plo
    bcc @nodet
    inc phi
@nodet:
    lda phi
    cmp #8
    bcc :+
    lda #$FF
    sta plo
    lda #7
    sta phi
:   ldy tmp3
    lda plo
    sta $4002,y
    lda phi
    cmp vlasthi,x
    beq :+
    sta vlasthi,x
    ora #$08
    sta $4003,y
    ; --- volume: echo / layer voice at half, swell, tremolo dips
:   lda vvol,x
    sta tmp4
    ldy style
    beq @full
    cpy #ST_GATE
    beq @full
    cpx lead                ; the arp itself
    beq @full
    lda axf                 ; mid arp crossfade: both are arps
    bne @full
    jsr layer_ok
    bne @half
    lda fx
    and #FX_UNI
    bne @full
@half:
    lsr tmp4
@full:
    lda fx                  ; swell: sustained voices fade in
    and #FX_SWELL
    beq @nosw
    lda style
    beq @sw
    cpx #1
    bne @nosw
    jsr layer_ok
    beq @nosw
@sw:
    lda vage,x
    lsr a
    lsr a
    cmp tmp4
    bcs @nosw
    sta tmp4
@nosw:
    lda mixv,x              ; fades, on an equal-power curve
    cmp #15
    bcs @nomix
    tay
    lda eqpow,y
    tay
    lda #0
    cpy #0
    beq @m0
:   clc
    adc tmp4
    dey
    bne :-
@m0:
    lsr a
    lsr a
    lsr a
    lsr a
    sta tmp4
@nomix:
    lda fx
    and #FX_TREM
    beq :+
    lda lfo
    lsr a
    and #7
    tay
    lda tmp4
    sec
    sbc tremdip,y
    bcs @tv
    lda #0
@tv:
    sta tmp4
:   ; --- duty: fixed, or swept for PWM sounds
    lda fx
    and #FX_PWM
    beq @fixed
    lda lfo
    lsr a
    lsr a
    lsr a
    stx tmp
    clc
    adc tmp
    and #3
    tay
    lda pwmduty,y
    jmp @duty
@fixed:
    ldy patch
    lda p_duty,y
@duty:
    ora #$30
    ora tmp4
    ldy tmp3
    sta $4000,y
    lda #4
    sta tmp3
    inx
    cpx #2
    beq :+
    jmp @ch
:
    lda trion
    beq @trioff
    lda #$FF
    sta $4008
    lda trinote
    sec
    sbc #12
    tay
    lda per_lo,y
    sta plo
    lda per_hi,y
    sta phi
    lda plo
    sta $400A
    lda phi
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

; dd = (phi:plo) >> Y. Keeps X.
pshift:
    lda plo
    sta dd
    lda phi
:   lsr a
    ror dd
    dey
    bne :-
    rts

; ---------------------------------------------------------------- drums
; kick + snare on the sample (DPCM) channel, hi-hats on the noise channel,
; 16 steps of 16th notes at the current tempo
drum_tick:
    inc beat_pos            ; bar clock at the chord tempo (16 x 16ths)
    lda #TF
    asl a
    asl a
    asl a
    asl a
    sta tmp
    lda beat_pos
    cmp tmp
    bcc :+
    lda #0
    sta beat_pos
:   lda drum_pat
    bne :+
    rts
:   dec drum_cnt
    beq :+
    rts
:   jsr dstep_len           ; next step: swung patterns lengthen the on-beat
    sta drum_cnt            ; 16ths and shorten the off-beat ones
    ldx drum_spd
    cpx #2
    bne :+
    lda #TF               ; double: odd tempos alternate floor / ceil
    lsr a
    bcc @nosw               ; (no swing at double speed)
    lda drum_step
    and #1
    beq @nosw
    inc drum_cnt
    jmp @nosw
:   ldx drum_pat
    lda dr_swing,x
    beq @nosw
    lda drum_cnt
    lsr a
    lsr a
    sta tmp
    lda drum_step
    and #1
    bne :+
    lda drum_cnt
    clc
    adc tmp
    sta drum_cnt
    jmp @nosw
:   lda drum_cnt
    sec
    sbc tmp
    sta drum_cnt
@nosw:
    lda drum_pat
    cmp #NUM_BUILTIN_DRUMS
    bcc @builtin
    sbc #NUM_BUILTIN_DRUMS  ; my beats: from the save RAM
    asl a
    asl a
    asl a
    asl a
    ora drum_step
    tax
    lda ud_steps,x
    jmp @got
@builtin:
    asl a
    asl a
    asl a
    asl a
    ora drum_step
    tax
    lda drum_patterns,x
@got:
    ldx fill_on             ; B + up: the fill takes over to the end of the bar
    beq :+
    ldx drum_step
    lda fill_pattern,x
:   ldx drop_on             ; B + down: kick and snare out
    beq :+
    and #(DR_HAT|DR_OPEN|DR_SOFT)
:   sta tmp
    and #(DR_KICK|DR_SNARE)     ; 1 kick, 2 snare, 3 both -> sample 0/1/2
    beq :+
    tax
    dex
    jsr dmc_play
:   ldx #0                  ; noise: the first instrument this step has
@ni:
    lda tmp
    and noise_bit,x
    bne @hit
    inx
    cpx #NUM_NOISE
    bne @ni
    jmp @step
@hit:
    jsr noise_start
@step:
    inc drum_step
    lda drum_pat            ; my beats: their own number of steps
    cmp #NUM_BUILTIN_DRUMS
    bcc @sixteen
    sbc #NUM_BUILTIN_DRUMS
    tax
    lda drum_step
    cmp ud_len,x
    bcc :+
    lda #0
    sta drum_step
    beq @bar
@sixteen:
    lda drum_step
    and #15
    sta drum_step
    bne :+
@bar:
    sta fill_on             ; a new bar: the fill is over
:   rts
; per frame: the noise channel's hits and decay
drum_frame:
    lda clap_n              ; clap: a few quick re-hits
    beq @dec
    dec clap_cnt
    bne @dec
    lda #3
    sta clap_cnt
    dec clap_n
    lda hat_peak
    sta hat_vol
@dec:
    lda hat_vol
    beq @out
    dec hat_cnt
    bne @out
    lda hat_rate
    sta hat_cnt
    dec hat_vol
@out:
    lda hat_vol
    ora #$30
    sta $400C
    lda hat_per
    sta $400E
    rts

; X = noise instrument (index into the noise_ tables)
noise_start:
    lda noise_vol,x
    sta hat_vol
    sta hat_peak
    lda noise_rate,x
    sta hat_rate
    sta hat_cnt
    lda noise_per,x
    sta hat_per
    lda noise_clap,x
    sta clap_n
    lda #3
    sta clap_cnt
    rts

; X = sample (0 kick, 1 snare, 2 kick + snare)
dmc_play:
    lda #$0F
    sta $4015
    lda dmc_rate,x
    sta $4010
    lda dmc_addr,x
    sta $4012
    lda dmc_len,x
    sta $4013
    lda #$1F
    sta $4015
    rts

; restart the pattern on beat 1 (next frame)
drum_sync:
    lda #0
    sta beat_pos
    sta drum_step
    lda #1
    sta drum_cnt
    rts

; snap the loop length to whole bars (over drums) or beats (no drums)
quantise_loop:
    lda #TF
    asl a
    asl a                   ; a beat
    ldy rec_drums
    beq :+
    asl a                   ; recorded over drums: a whole bar
    asl a
:   sta tmp                 ; f = frames per unit
    lsr a
    sta tmp2                ; f / 2
    lda loop_len
    sta loop_pos
    lda loop_len+1
    sta loop_pos+1
    lda #0
    sta ptr2
    sta ptr2+1              ; q
@div:
    lda loop_pos+1
    bne @sub
    lda loop_pos
    cmp tmp
    bcc @rem
@sub:
    lda loop_pos
    sec
    sbc tmp
    sta loop_pos
    lda loop_pos+1
    sbc #0
    sta loop_pos+1
    inc ptr2
    bne @div
    inc ptr2+1
    jmp @div
@rem:
    lda loop_pos            ; round to the nearest step
    cmp tmp2
    bcc :+
    inc ptr2
    bne :+
    inc ptr2+1
:   lda ptr2
    ora ptr2+1
    bne :+
    inc ptr2                ; at least one step
:   lda #0
    sta loop_len
    sta loop_len+1
@mul:
    lda ptr2
    ora ptr2+1
    beq @done
    lda loop_len
    clc
    adc tmp
    sta loop_len
    lda loop_len+1
    adc #0
    sta loop_len+1
    lda ptr2
    bne :+
    dec ptr2+1
:   dec ptr2
    jmp @mul
@done:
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
; A = 0..255 in decimal, no leading zeros
sb_num:
    ldx #0
@h: cmp #100
    bcc @hd
    sbc #100
    inx
    jmp @h
@hd:
    sta numv
    stx numh
    txa
    beq :+
    ora #'0'
    jsr sb_char
:   lda numv
    ldx #0
@t: cmp #10
    bcc @td
    sbc #10
    inx
    jmp @t
@td:
    sta numv
    txa
    ora numh
    beq :+
    txa
    ora #'0'
    jsr sb_char
:   lda numv
    ora #'0'
    jmp sb_char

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
    lda menu_on
    ora drum_scr
    ora vis_mode            ; (the garden app shows only the garden)
    beq :+
    rts
:   jsr calc_spell
    ldx #ROW_KEY
    jsr row_clear
    jsr sb_reset
    SBS s_key
    lda key
    jsr sb_note
    lda #' '
    jsr sb_char
    SBT mode_lo, mode_hi, mode
    ldx #ROW_KEY
    ldy #2
    jsr row_put
    lda group
    beq :+
    jsr sb_reset
    SBT grp_lo, grp_hi, group
    ldx #ROW_KEY
    ldy #17
    jsr row_put
:

    ldx #ROW_STYLE
    jsr row_clear
    jsr sb_reset
    SBS s_arp
    SBT style_lo, style_hi, style
    ldx #ROW_STYLE
    ldy #2
    jsr row_put
    jsr sb_reset
    SBS s_beat
    SBT drum_lo, drum_hi, drum_pat
    ldx #ROW_STYLE
    ldy #17
    jsr row_put

    ldx #ROW_SOUND
    jsr row_clear
    jsr sb_reset
    SBS s_sound
    SBT patch_lo, patch_hi, patch
    ldx #ROW_SOUND
    ldy #2
    jsr row_put
    jsr sb_reset
    lda tempo
    jsr sb_num
    SBS s_bpm
    ldx #ROW_SOUND
    ldy #18                 ; (a sound's name can be 10 letters)
    jsr row_put

    lda #1
    sta dirty+ROW_KEY
    sta dirty+ROW_STYLE
    sta dirty+ROW_SOUND
    rts

show_ready:
    lda menu_on
    ora b_mode
    beq :+
    rts
:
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
    lda #1
    sta have_chord
    lda menu_on
    ora b_mode
    beq :+
    rts
:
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
    lda group               ; chord groups: numeral from the root's distance
    beq @deg
    lda rootoff
    tax
    lda quality
    cmp #1
    beq :+
    cmp #2
    beq :+
    lda semu_lo,x
    sta ptr
    lda semu_hi,x
    sta ptr+1
    jmp @rom
:   lda seml_lo,x
    sta ptr
    lda seml_hi,x
    sta ptr+1
    jmp @rom
@deg:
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
    lda group
    bne :+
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
    lda menu_on
    ora b_mode
    beq :+
    rts
:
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

; ---------------------------------------------------------------- garden
; Plants grow out of the keyboard as you play. Every note played adds
; growth to the column above its key (a little to either side, at random);
; a column that has grown all the way spreads to an empty one nearby, or
; re-blooms. Each plant gets a random look (leaves, twigs) and a flower
; picked from the note; higher notes grow taller plants. On every beat the
; flowers brighten; the colours follow the key. When nothing has played for
; a few seconds the garden slowly dies back.

g_rand:
    lda g_rng
    asl a
    bcc :+
    eor #$1D
:   sta g_rng
    rts

; A = MIDI note being played (keeps X)
garden_note:
    stx g_sx
    ldx garden_on
    bne :+
    ldx g_sx
    rts
:   sta g_note
    lda #0
    sta g_quiet
    lda g_note              ; pitch class
:   cmp #12
    bcc :+
    sbc #12
    jmp :-
:   tay
    jsr g_rand
    and #3
    clc
    adc pc_col,y
    adc #KB_COL-1
    sta g_col
    tya                     ; flower: from the note, with a little chance
    sta g_lvl
    jsr g_rand
    and #1
    clc
    adc g_lvl
    and #3
    sta g_lvl               ; (flower kind for a new plant)
    ldy #4                  ; full grown: spread to an empty spot nearby
@find:
    ldx g_col
    lda g_tgt,x
    bne @taken
    lda g_tgt-1,x           ; empty, with room either side: plant here
    ora g_tgt+1,x
    beq @new
    jmp @try
@taken:
    lda g_h,x
    cmp g_tgt,x
    bcc @feed
@try:
    dey
    beq @rebloom
    jsr g_rand
    and #7
    sec
    sbc #3
    bne :+
    lda #4
:   clc
    adc g_col
    cmp #1
    bcc @find
    cmp #31
    bcs @find
    sta g_col
    jmp @find
@rebloom:
    ldx g_col               ; nowhere to go: a new flower here, if grown
    lda g_tgt,x
    beq @r
    lda g_h,x
    cmp g_tgt,x
    bcc @feed
    jsr g_rand
    and #3
    sta g_kind,x
    stx g_col
    lda g_h,x
    sta g_lvl
    jsr g_queue_at
    jmp @r
@new:
    lda g_lvl
    sta g_kind,x
    jsr g_rand
    sta g_seed,x
    lda g_note              ; height: 2 + (note - 36) / 8, at most G_MAX
    sec
    sbc #36
    bcs :+
    lda #0
:   lsr a
    lsr a
    lsr a
    sta g_tmp
    jsr g_rand              ; and a bit of chance
    and #3
    clc
    adc g_tmp
    adc #1
    cmp #G_MAX+1
    bcc :+
    lda #G_MAX
:   sta g_tgt,x
@feed:
    lda #0
    sta g_wilt,x
    lda g_en,x
    cmp #12
    bcs @r
    adc #2
    sta g_en,x
@r: ldx g_sx
    rts

; per beat
g_beat:
    lda gate
    ora drum_pat
    beq :+
    lda #8
    sta g_flash
:   rts

; per frame
garden_tick:
    jsr g_rand              ; (time stirs the randomness)
    lda gate                ; a chord ringing is not quiet
    beq :+
    lda #0
    sta g_quiet
:   lda g_quiet
    cmp #255
    beq :+
    inc g_quiet
:   lda garden_on
    beq @r
    lda menu_on
    ora drum_scr
    bne @r
    jsr g_colours
    inc g_clock
    lda g_clock
    and #3
    bne @wilt
    ldy #32                 ; grow: the next plant with growth waiting
@scan:
    ldx g_scan
    inx
    txa
    and #31
    sta g_scan
    tax
    lda g_en,x
    beq @nx
    lda g_h,x
    cmp g_tgt,x
    bcc @grow
    dec g_en,x              ; grown: let it go
@nx:
    dey
    bne @scan
    jmp @wilt
@grow:
    dec g_en,x
    stx g_col
    inc g_h,x
    lda g_h,x
    sta g_lvl
    jsr g_queue_at          ; new top
    dec g_lvl
    beq @wilt
    jsr g_queue_at          ; the old top becomes stem
@wilt:
    lda g_quiet             ; quiet for 3 s: die back, a bit every 1/3 s
    cmp #180
    bcc @r
    lda g_clock
    and #15
    bne @r
    ldy #32
@ws:
    ldx g_wscan
    inx
    txa
    and #31
    sta g_wscan
    tax
    lda g_h,x
    bne @shrink
    dey
    bne @ws
@r: rts
@shrink:
    stx g_col
    sta g_lvl
    lda #0                  ; clear the top
    jsr g_queue_tile
    ldx g_col
    lda #1
    sta g_wilt,x
    lda #0
    sta g_en,x
    dec g_h,x
    lda g_h,x
    sta g_lvl
    bne :+
    sta g_tgt,x             ; gone
    rts
:   jmp g_queue_at

; garden colours: stems by major / minor, flowers by key, brighter on a beat
g_colours:
    lda g_clock
    and #15
    beq :+
    lda g_flash
    beq @r
:   ldx key
    lda key_flower,x
    ldy g_flash
    beq :+
    dec g_flash
    cpy #2
    bcc :+
    clc                     ; (blooming)
    adc #$10
:   sta gpal_f
    ldx mode
    lda mode_stem,x
    sta gpal_g
    lda #1
    sta gpal_req
@r: rts

; queue the tile for (g_col, g_lvl)
g_queue_at:
    ldx g_col
    ldy g_lvl
    jsr g_tile_at
; queue A for (g_col, g_lvl)
g_queue_tile:
    ldx menu_on             ; only on the play screen (a re-bloom can come
    bne @r                  ; from a note while the menu or drums are up)
    ldx drum_scr
    bne @r
    ldx gq_n
    cpx #8                  ; (a few at a time; full: shows on the next redraw)
    bcs @r
    sta gq_t,x
    lda #G_GROUND           ; row = G_GROUND - level
    sec
    sbc g_lvl
    pha
    lsr a
    lsr a
    lsr a
    ora #$20
    sta gq_hi,x
    pla
    asl a
    asl a
    asl a
    asl a
    asl a
    ora g_col
    sta gq_lo,x
    inc gq_n
@r: rts

; X = column, Y = level (1 = bottom) -> A = tile
g_tile_at:
    tya
    cmp g_h,x
    beq @top
    bcs @none
    lda g_seed,x            ; a stem piece: leaves and twigs from the seed
    eor lvl_mix,y
    and #7
    tay
    lda stem_var,y
    rts
@none:
    lda #0
    rts
@top:
    lda g_wilt,x
    beq :+
    lda #G_STUB
    rts
:   lda g_h,x
    cmp g_tgt,x
    bcc :+
    ldy g_kind,x            ; grown: in flower
    lda flower_tile,y
    rts
:   cmp #1
    bne :+
    lda #G_SPROUT
    rts
:   lda #G_BUD
    rts

; rendering off: draw the whole garden
garden_draw_all:
    lda menu_on
    ora drum_scr
    beq :+
    rts
:   lda #0
    sta gq_n
    lda #G_MAX
    sta g_lvl
@row:
    lda #G_GROUND
    sec
    sbc g_lvl
    pha
    lsr a
    lsr a
    lsr a
    ora #$20
    sta PPUADDR
    pla
    asl a
    asl a
    asl a
    asl a
    asl a
    sta PPUADDR
    ldx #0
@col:
    ldy g_lvl
    jsr g_tile_at
    sta PPUDATA
    inx
    cpx #32
    bne @col
    dec g_lvl
    bne @row
    lda #>($2000+G_GROUND*32+1) ; the ground: a thin line that sets the
    sta PPUADDR                 ; keys apart
    lda #<($2000+G_GROUND*32+1)
    sta PPUADDR
    lda #G_GROUND_T
    ldx #30
:   sta PPUDATA
    dex
    bne :-
    lda #1
    sta gpal_req
    rts

; menu: garden off (or on again): start empty
garden_clear:
    ldx #31
    lda #0
:   sta g_h,x
    sta g_tgt,x
    sta g_en,x
    sta g_wilt,x
    dex
    bpl :-
    rts

; ---------------------------------------------------------------- data
.segment "RODATA"

garden_attr:                ; attribute rows 2..4 (tile rows 8..19)
    .byte $55,$55,$55,$55,$55,$55,$55,$55
    .byte $55,$55,$55,$55,$55,$55,$55,$55
    .byte $05,$05,$05,$05,$05,$05,$05,$05
pc_col:      .byte 0, 2, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13   ; pitch class -> column on the keys
stem_var:    .byte G_STEM, G_LEAF_L, G_STEM, G_LEAF_R, G_LEAF_B, G_TWIG_L, G_STEM, G_TWIG_R
lvl_mix:     .byte 0, $00, $5B, $A6, $3D, $C1, $72, $1E, $E9
flower_tile: .byte G_TULIP, G_DAISY, G_BLOSSOM, G_BERRY
key_flower:  .byte $16, $25, $28, $24, $27, $15, $22, $26, $14, $21, $17, $23
mode_stem:   .byte $2A, $1A
palette:
    .byte $0F,$30,$27,$00, $0F,$30,$2A,$25, $0F,$30,$27,$00, $0F,$30,$27,$00
    .byte $0F,$30,$27,$00, $0F,$30,$27,$00, $0F,$30,$27,$00, $0F,$30,$27,$00

ROWY_KEY   = 4
ROWY_BIG   = 6
ROWY_NUM   = 8
ROWY_KB    = 18             ; the garden grows on rows 9..16, the ground line is 17
ROWY_STYLE = 22
ROWY_SOUND = 24
ROWY_LOOP  = 26

.define ROWPPU $2000+ROWY_KEY*32, $2000+ROWY_BIG*32, $2000+(ROWY_BIG+1)*32, $2000+ROWY_NUM*32, $2000+ROWY_KB*32, $2000+(ROWY_KB+1)*32, $2000+(ROWY_KB+2)*32, $2000+ROWY_STYLE*32, $2000+ROWY_SOUND*32, $2000+ROWY_LOOP*32, $2000+29*32, $2000+29*32, $2000+29*32
rowppu_lo: .lobytes ROWPPU
rowppu_hi: .hibytes ROWPPU
; settings screen: title on row 7, the eight lines on rows 9, 11, ... 23
.define MROWPPU $2000+4*32, $2000+6*32, $2000+8*32, $2000+10*32, $2000+12*32, $2000+14*32, $2000+16*32, $2000+18*32, $2000+20*32, $2000+22*32, $2000+24*32, $2000+26*32, $2000+28*32
mrowppu_lo: .lobytes MROWPPU
.define DROWPPU $2000+ROWY_KEY*32, $2000+11*32, $2000+12*32, $2000+13*32, $2000+14*32, $2000+15*32, $2000+16*32, $2000+17*32, $2000+ROWY_SOUND*32, $2000+ROWY_LOOP*32, $2000+29*32, $2000+29*32, $2000+29*32
drowppu_lo: .lobytes DROWPPU
drowppu_hi: .hibytes DROWPPU
mrowppu_hi: .hibytes MROWPPU
.define ROWOFF rowbuf, rowbuf+32, rowbuf+64, rowbuf+96, rowbuf+128, rowbuf+160, rowbuf+192, rowbuf+224, rowbuf+256, rowbuf+288, rowbuf+320, rowbuf+352, rowbuf+384
rowoff_lo: .lobytes ROWOFF
rowoff_hi: .hibytes ROWOFF

.macro AT row, col
    .byte >($2000 + row*32 + col), <($2000 + row*32 + col)
.endmacro
; the name on screen: change it here (centred automatically, up to 32)
.define TITLE "CHORD BOX"
static_text:
    AT 2, (32 - .strlen(TITLE)) / 2
    .byte TITLE, 0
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
modes_lo: .lobytes mode_major, mode_minor
modes_hi: .hibytes mode_major, mode_minor
; relative-major offset per mode, for choosing sharps or flats
spell_off: .byte 0, 3
;              C  Db D  Eb E  F  F# G  Ab A  Bb B
flatkey:  .byte 0, 1, 0, 1, 0, 1, 0, 0, 1, 0, 1, 0
sharp_names: .byte "C",0,"C#","D",0,"D#","E",0,"F",0,"F#","G",0,"G#","A",0,"A#","B",0
flat_names:  .byte "C",0,"Db","D",0,"Eb","E",0,"F",0,"Gb","G",0,"Ab","A",0,"Bb","B",0

oct12:    .byte 12, 24, 36, 48, 60, 72      ; 12*(octave+1), octave 0..5
bassbase: .byte 24, 24, 24, 24, 36, 48

; sounds: duty (pre-shifted), peak, sustain, frames per decay step, effects
;          SOFT  BRIGHT NASAL PLUCK STRNG CHORUS SWEEP VIBRA BLIP  LASER WOBBL DREAM
p_duty_rom: .byte $80,  $40,  $00,  $40,  $40,  $40,  $00,  $80,  $80,  $40,  $80,  $80
p_peak_rom: .byte 9,    11,   11,   12,   11,    10,   10,   10,   11,   12,   11,   8
p_sust_rom: .byte 7,    6,    6,    0,    10,    7,    7,    8,    4,    2,    9,    6
p_rate_rom: .byte 4,    3,    3,    2,    8,    4,    4,    6,    2,    2,    8,    8
p_fx_rom:   .byte 0,    0,    0,    0,    FX_SWELL|FX_VIB,    FX_UNI, FX_PWM, FX_VIB, FX_BLIP, FX_ZAP, FX_TREM, FX_PWM|FX_VIB|FX_UNI

zapoff:  .byte 24, 20, 16, 12, 9, 6, 3, 1     ; laser: semitones above the note
vibmag:  .byte 0, 1, 2, 1, 0, 1, 2, 1         ; vibrato shape (second half goes sharp)
tremdip: .byte 0, 1, 3, 5, 6, 5, 3, 1         ; wobble: volume dip
pwmduty: .byte $00, $40, $80, $40             ; sweep: 12.5 -> 25 -> 50 -> 25 %


; drum patterns: 16 steps each. K kick, S snare (sample + noise crack),
; H closed hat, h soft hat, O open hat, G ghost snare / rim, C clap
DR_KICK  = 1
DR_SNARE = 2
DR_HAT   = 4
DR_OPEN  = 8
DR_SOFT  = 16
DR_CLAP  = 32
DR_GHOST = 64
K = DR_KICK
S = DR_SNARE
H = DR_HAT
O = DR_OPEN
h = DR_SOFT
C = DR_CLAP
G = DR_GHOST
drum_patterns:
    ;     1    e    +    a    2    e    +    a    3    e    +    a    4    e    +    a
    .byte 0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0   ; off
    .byte K|H, 0,   H,   0,   S|H, 0,   H,   0,   K|H, 0,   K|H, 0,   S|H, 0,   H,   h   ; rock
    .byte K|H, h,   H,   K|h, S|H, h,   G,   h,   H,   G,   K|H, h,   S|H, h,   O,   K|h ; funk
    .byte K|H, 0,   H,   0,   S|H, 0,   H,   K,   K|H, 0,   K|H, 0,   S|H, 0,   H,   G   ; boom bap (swung)
    .byte K,   h,   O,   h,   K|C, h,   O,   h,   K,   h,   O,   h,   K|C, h,   O,   h   ; house
    .byte K|H, h,   O,   h,   K|S, h,   O,   h,   K|H, h,   O,   h,   K|S, h,   O,   H   ; disco
    .byte K|H, 0,   H,   0,   H,   0,   H,   K,   S|H, 0,   H,   0,   H,   0,   K|H, h   ; half-time
    .byte K|H, 0,   K|H, 0,   S|H, 0,   H,   G,   H,   G,   K|H, K,   S|H, 0,   H,   G   ; break
    .byte K|G, h,   h,   K|G, K|h, h,   G,   K|h, K|h, h,   G,   K|h, K|h, G,   h,   K|h ; latin
    .byte K|H, H,   H,   H,   H,   H,   H,   K|H, S|C, H,   H,   K|H, H,   H,   O,   H   ; trap
    .byte K|h, 0,   h,   0,   S|h, 0,   h,   0,   K|h, 0,   K|h, 0,   S|h, 0,   h,   0   ; ballad
    .byte K|H, 0,   H,   0,   S|H, 0,   H,   G,   K|H, 0,   H,   K,   S|H, 0,   H,   G   ; shuffle (swung)
    ; Puerto Rico
    .byte K|h, 0,   h,   S,   K|h, 0,   S,   0,   K|h, 0,   h,   S,   K|h, 0,   S,   0   ; reggaeton (dembow)
    .byte K,   0,   C,   h,   K,   0,   C,   h,   K,   0,   C,   h,   K,   h,   C,   h   ; plena (panderos)
    .byte K|h, 0,   G,   K|h, G,   G,   K|h, G,   h,   0,   G,   K|h, G,   G,   K|h, G   ; bomba (sica: barril + cua)
; B + up: snare fill, building to the next bar (played from wherever it starts)
fill_pattern:
    .byte K|S, 0,   S,   0,   K|S, 0,   S,   G,   K|S, G,   S,   G,   S,   S,   S|K, S|C
spd_ticks: .byte TF*4, TF*2, TF, TF/2     ; arp / bass speeds: 1/4 .. 1/32
dr_swing: .byte 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0
          .res NUM_SLOTS, 0

; noise instruments, in priority order (one noise voice): bit, start
; volume, frames per volume step, noise period (0 = highest), clap re-hits
NUM_NOISE = 6
noise_bit:  .byte DR_CLAP, DR_SNARE, DR_GHOST, DR_OPEN, DR_HAT, DR_SOFT
noise_vol:  .byte 12,      11,       6,        8,       9,      5
noise_rate: .byte 1,       2,        1,        4,       1,      1
noise_per:  .byte 4,       5,        6,        1,       0,      0
noise_clap: .byte 2,       0,        0,        0,       0,      0

s_arp:      .byte "ARP ", 0
s_beat:     .byte "DRUM ", 0
s_drums:    .byte "DRUMS ", 0
; d-pad map: up-left, up, up-right / left, centre, right / down-left, down, down-right
; the d-pad cross drawn in drum mode (7 rows x 32 tiles, rows BIG0..STYLE)
dcross:
    .byte 0,0,0,0,0,0,0,0,0,0,0,BOX_TL,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_TR,0,0,0,0,0,0,0,0,0,0,0
    .byte 0,0,0,0,0,0,0,0,0,0,0,BOX_V,0,0,0,0,0,0,0,0,BOX_V,0,0,0,0,0,0,0,0,0,0,0
    .byte 0,BOX_TL,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_BR,0,0,0,0,0,0,0,0,BOX_BL,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_TR,0
    .byte 0,BOX_V,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,BOX_V,0
    .byte 0,BOX_BL,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_TR,0,0,0,0,0,0,0,0,BOX_TL,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_BR,0
    .byte 0,0,0,0,0,0,0,0,0,0,0,BOX_V,0,0,0,0,0,0,0,0,BOX_V,0,0,0,0,0,0,0,0,0,0,0
    .byte 0,0,0,0,0,0,0,0,0,0,0,BOX_BL,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_H,BOX_BR,0,0,0,0,0,0,0,0,0,0,0
dm_fill: .byte "^ FILL", 0
dm_drop: .byte "v DROP", 0
dm_back: .byte "v BACK", 0
dc_on:   .byte "ON", 0
dc_drop: .byte "DROPPED", 0
dm_slow: .byte "< SLOWER", 0
dm_fast: .byte "FASTER >", 0
dcx_h:   .byte "x1/2", 0
dcx_1:   .byte "x1", 0
dcx_2:   .byte "x2", 0
dcx_lo:  .lobytes dcx_h, dcx_1, dcx_2
dcx_hi:  .hibytes dcx_h, dcx_1, dcx_2
dcx_col: .byte 14, 15, 15
s_settings: .byte "SETTINGS   (START TO PLAY)", 0
s_empty_loop: .byte "EMPTY", 0
s_clear:    .byte "< CLEAR >", 0
mlabel_o: .byte "SOUND", 0
mlabel_a: .byte "ARP", 0
mlabel_g: .byte "XFADE (A)", 0
mlabel_l: .byte "LAYER (B)", 0
mlabel_b: .byte "DRUM", 0
mlabel_t: .byte "TEMPO", 0
mlabel_k: .byte "KEY", 0
mlabel_r: .byte "CHORDS", 0
mlabel_ds: .byte "DRUM SPEED", 0
mlabel_gd: .byte "GARDEN", 0
mlabel_sg: .byte "SONG", 0
mlabel_bs: .byte "BASS", 0
mlabel_ex: .byte "EXIT", 0
s_exit_hint: .byte "(A: APP MENU)", 0
s_off2: .byte "OFF", 0
s_on2:  .byte "ON", 0
onoff_lo: .lobytes s_off2, s_on2
onoff_hi: .hibytes s_off2, s_on2
mlabel_lo: .lobytes mlabel_o, mlabel_a, mlabel_g, mlabel_b, mlabel_ds, mlabel_t, mlabel_k, mlabel_r, mlabel_gd, mlabel_sg, mlabel_bs, mlabel_ex
mlabel_hi: .hibytes mlabel_o, mlabel_a, mlabel_g, mlabel_b, mlabel_ds, mlabel_t, mlabel_k, mlabel_r, mlabel_gd, mlabel_sg, mlabel_bs, mlabel_ex
ds_half: .byte "HALF", 0
ds_same: .byte "SAME", 0
ds_dbl:  .byte "DOUBLE", 0
dspd_lo: .lobytes ds_half, ds_same, ds_dbl
dspd_hi: .hibytes ds_half, ds_same, ds_dbl

; d-pad chord groups. 8 chords each, in d-pad order: Up, Up-Right, Right,
; Down-Right, Down, Down-Left, Left, Up-Left. Root = semitones above the
; key, then quality (0 maj 1 min 2 dim 3 aug 4 sus4 5 power) + 7th<<4
; (1 dim7, 2 minor 7th, 3 major 7th). Group 0 is the key's own scale.
; The main progression of each group runs clockwise round Up/Right/Down/Left.
grp_root:
    .byte 0, 0, 0, 0, 0, 0, 0, 0   ; SCALE
    .byte 0, 2, 7, 4, 9, 10, 5, 0   ; POP
    .byte 0, 2, 5, 7, 7, 4, 9, 0   ; FOLK
    .byte 0, 3, 5, 9, 7, 8, 10, 0   ; ROCK
    .byte 0, 2, 9, 4, 5, 7, 7, 0   ; DOO-WOP
    .byte 0, 6, 5, 2, 7, 3, 10, 0   ; BLUES
    .byte 0, 5, 8, 7, 3, 7, 10, 0   ; REGGAETON
    .byte 0, 3, 5, 10, 8, 2, 7, 0   ; SAD
    .byte 0, 4, 2, 5, 7, 9, 9, 6   ; JAZZ
    .byte 0, 2, 5, 7, 9, 10, 4, 3   ; LO-FI
grp_q:
    .byte $00, $00, $00, $00, $00, $00, $00, $00   ; SCALE
    .byte $00, $01, $00, $01, $01, $00, $00, $30   ; POP
    .byte $00, $01, $00, $04, $00, $01, $01, $04   ; FOLK
    .byte $05, $05, $05, $01, $05, $05, $05, $00   ; ROCK
    .byte $00, $01, $01, $01, $00, $20, $00, $20   ; DOO-WOP
    .byte $20, $12, $20, $21, $20, $00, $20, $00   ; BLUES
    .byte $01, $01, $00, $01, $00, $20, $00, $21   ; REGGAETON
    .byte $01, $00, $01, $00, $00, $22, $00, $21   ; SAD
    .byte $30, $21, $21, $30, $20, $20, $21, $22   ; JAZZ
    .byte $30, $21, $30, $20, $21, $30, $21, $30   ; LO-FI
q_iv3: .byte 4, 3, 3, 4, 5, 7          ; maj min dim aug sus4 power
q_iv5: .byte 7, 7, 6, 8, 7, 12
s_iv7: .byte 0, 9, 10, 11
gn_scale: .byte "SCALE", 0
gn_pop: .byte "POP", 0
gn_folk: .byte "FOLK", 0
gn_rock: .byte "ROCK", 0
gn_doowop: .byte "DOO-WOP", 0
gn_blues: .byte "BLUES", 0
gn_reggaeton: .byte "REGGAETON", 0
gn_sad: .byte "SAD", 0
gn_jazz: .byte "JAZZ", 0
gn_lofi: .byte "LO-FI", 0
grp_lo: .lobytes gn_scale, gn_pop, gn_folk, gn_rock, gn_doowop, gn_blues, gn_reggaeton, gn_sad, gn_jazz, gn_lofi
grp_hi: .hibytes gn_scale, gn_pop, gn_folk, gn_rock, gn_doowop, gn_blues, gn_reggaeton, gn_sad, gn_jazz, gn_lofi
su0: .byte "I", 0
sl0: .byte "i", 0
su1: .byte "bII", 0
sl1: .byte "bii", 0
su2: .byte "II", 0
sl2: .byte "ii", 0
su3: .byte "bIII", 0
sl3: .byte "biii", 0
su4: .byte "III", 0
sl4: .byte "iii", 0
su5: .byte "IV", 0
sl5: .byte "iv", 0
su6: .byte "#IV", 0
sl6: .byte "#iv", 0
su7: .byte "V", 0
sl7: .byte "v", 0
su8: .byte "bVI", 0
sl8: .byte "bvi", 0
su9: .byte "VI", 0
sl9: .byte "vi", 0
su10: .byte "bVII", 0
sl10: .byte "bvii", 0
su11: .byte "VII", 0
sl11: .byte "vii", 0
semu_lo: .lobytes su0, su1, su2, su3, su4, su5, su6, su7, su8, su9, su10, su11
semu_hi: .hibytes su0, su1, su2, su3, su4, su5, su6, su7, su8, su9, su10, su11
seml_lo: .lobytes sl0, sl1, sl2, sl3, sl4, sl5, sl6, sl7, sl8, sl9, sl10, sl11
seml_hi: .hibytes sl0, sl1, sl2, sl3, sl4, sl5, sl6, sl7, sl8, sl9, sl10, sl11

menu_rows: .byte ROW_BIG0, ROW_BIG1, ROW_NUM, ROW_KB0, ROW_KB1, ROW_KB2, ROW_STYLE, ROW_SOUND, ROW_LOOP, ROW_X1, ROW_X2, ROW_X3
; crossfade length in beats (tools/gen.py XF_BEATS must match)
xb0:  .byte "1/2 BEAT", 0
xb1:  .byte "1 BEAT", 0
xb2:  .byte "2 BEATS", 0
xb3:  .byte "3 BEATS", 0
xb4:  .byte "4 BEATS", 0
xb5:  .byte "6 BEATS", 0
xb6:  .byte "8 BEATS", 0
xb7:  .byte "12 BEATS", 0
xb8:  .byte "16 BEATS", 0
xb9:  .byte "24 BEATS", 0
xb10: .byte "32 BEATS", 0
glide_lo: .lobytes xb0, xb1, xb2, xb3, xb4, xb5, xb6, xb7, xb8, xb9, xb10
glide_hi: .hibytes xb0, xb1, xb2, xb3, xb4, xb5, xb6, xb7, xb8, xb9, xb10
; fade position 0..15 -> gain /16 on a quarter sine, so a voice fading out
; and one fading in add up to a steady loudness (no dip in the middle)
eqpow:    .byte 0, 2, 3, 5, 7, 8, 9, 11, 12, 13, 14, 15, 15, 16, 16, 16
y_pad:   .byte "PAD", 0
y_drone: .byte "DRONE", 0
y_oct:   .byte "OCTAVE", 0
layer_lo: .lobytes y_pad, y_drone, y_oct
layer_hi: .hibytes y_pad, y_drone, y_oct
d_off:   .byte "OFF", 0
d_rock:  .byte "ROCK", 0
d_funk:  .byte "FUNK", 0
d_boom:  .byte "BOOM BAP", 0
d_house: .byte "HOUSE", 0
d_disco: .byte "DISCO", 0
d_half:  .byte "HALF-TIME", 0
d_brk:   .byte "BREAK", 0
d_latin: .byte "LATIN", 0
d_trap:  .byte "TRAP", 0
d_ball:  .byte "BALLAD", 0
d_shuf:  .byte "SHUFFLE", 0
d_regg:  .byte "REGGAETON", 0
d_plena: .byte "PLENA", 0
d_bomba: .byte "BOMBA", 0
drum_lo: .lobytes d_off, d_rock, d_funk, d_boom, d_house, d_disco, d_half, d_brk, d_latin, d_trap, d_ball, d_shuf, d_regg, d_plena, d_bomba
    .lobytes sv_names + NM_SIZE*(1*NUM_SLOTS + 0)
    .lobytes sv_names + NM_SIZE*(1*NUM_SLOTS + 1)
    .lobytes sv_names + NM_SIZE*(1*NUM_SLOTS + 2)
    .lobytes sv_names + NM_SIZE*(1*NUM_SLOTS + 3)
    .lobytes sv_names + NM_SIZE*(1*NUM_SLOTS + 4)
    .lobytes sv_names + NM_SIZE*(1*NUM_SLOTS + 5)
    .lobytes sv_names + NM_SIZE*(1*NUM_SLOTS + 6)
    .lobytes sv_names + NM_SIZE*(1*NUM_SLOTS + 7)
    .lobytes sv_names + NM_SIZE*(1*NUM_SLOTS + 8)
    .lobytes sv_names + NM_SIZE*(1*NUM_SLOTS + 9)
    .lobytes sv_names + NM_SIZE*(1*NUM_SLOTS + 10)
    .lobytes sv_names + NM_SIZE*(1*NUM_SLOTS + 11)
    .lobytes sv_names + NM_SIZE*(1*NUM_SLOTS + 12)
    .lobytes sv_names + NM_SIZE*(1*NUM_SLOTS + 13)
    .lobytes sv_names + NM_SIZE*(1*NUM_SLOTS + 14)
    .lobytes sv_names + NM_SIZE*(1*NUM_SLOTS + 15)
drum_hi: .hibytes d_off, d_rock, d_funk, d_boom, d_house, d_disco, d_half, d_brk, d_latin, d_trap, d_ball, d_shuf, d_regg, d_plena, d_bomba
    .hibytes sv_names + NM_SIZE*(1*NUM_SLOTS + 0)
    .hibytes sv_names + NM_SIZE*(1*NUM_SLOTS + 1)
    .hibytes sv_names + NM_SIZE*(1*NUM_SLOTS + 2)
    .hibytes sv_names + NM_SIZE*(1*NUM_SLOTS + 3)
    .hibytes sv_names + NM_SIZE*(1*NUM_SLOTS + 4)
    .hibytes sv_names + NM_SIZE*(1*NUM_SLOTS + 5)
    .hibytes sv_names + NM_SIZE*(1*NUM_SLOTS + 6)
    .hibytes sv_names + NM_SIZE*(1*NUM_SLOTS + 7)
    .hibytes sv_names + NM_SIZE*(1*NUM_SLOTS + 8)
    .hibytes sv_names + NM_SIZE*(1*NUM_SLOTS + 9)
    .hibytes sv_names + NM_SIZE*(1*NUM_SLOTS + 10)
    .hibytes sv_names + NM_SIZE*(1*NUM_SLOTS + 11)
    .hibytes sv_names + NM_SIZE*(1*NUM_SLOTS + 12)
    .hibytes sv_names + NM_SIZE*(1*NUM_SLOTS + 13)
    .hibytes sv_names + NM_SIZE*(1*NUM_SLOTS + 14)
    .hibytes sv_names + NM_SIZE*(1*NUM_SLOTS + 15)


; keyboard: white keys C D E F G A B
white_pc:    .byte 0, 2, 4, 5, 7, 9, 11
left_black:  .byte $FF, 1, 3, $FF, 6, 8, 10
right_black: .byte 1, 3, $FF, 6, 8, 10, $FF

; strings
s_key:   .byte "KEY ", 0
s_bpm:   .byte " BPM", 0
s_sound: .byte "SOUND ", 0
s_ready: .byte "PRESS THE D-PAD", 0
s_up8:   .byte " 8VA", 0
s_empty: .byte 0

l_empty: .byte "SELECT: RECORD A LOOP", 0
l_armed: .byte "REC  (STARTS ON A CHORD)", 0
l_rec:   .byte "REC  - SELECT TO PLAY", 0
l_play:  .byte "LOOP", 0
l_stop:  .byte "STOPPED", 0
ls_lo: .lobytes l_empty, l_armed, l_rec, l_play, l_stop
ls_hi: .hibytes l_empty, l_armed, l_rec, l_play, l_stop

m_major: .byte "MAJOR", 0
m_minor: .byte "MINOR", 0
mode_lo: .lobytes m_major, m_minor
mode_hi: .hibytes m_major, m_minor

st_chord: .byte "OFF", 0
st_up:    .byte "UP", 0
st_down:  .byte "DOWN", 0
st_ud:    .byte "UP-DOWN", 0
st_rnd:   .byte "RANDOM", 0
st_oct:   .byte "OCTAVES", 0
st_gate:  .byte "GATE", 0
style_lo: .lobytes st_chord, st_up, st_down, st_ud, st_rnd, st_oct, st_gate
    .lobytes sv_names + NM_SIZE*(0*NUM_SLOTS + 0)
    .lobytes sv_names + NM_SIZE*(0*NUM_SLOTS + 1)
    .lobytes sv_names + NM_SIZE*(0*NUM_SLOTS + 2)
    .lobytes sv_names + NM_SIZE*(0*NUM_SLOTS + 3)
    .lobytes sv_names + NM_SIZE*(0*NUM_SLOTS + 4)
    .lobytes sv_names + NM_SIZE*(0*NUM_SLOTS + 5)
    .lobytes sv_names + NM_SIZE*(0*NUM_SLOTS + 6)
    .lobytes sv_names + NM_SIZE*(0*NUM_SLOTS + 7)
    .lobytes sv_names + NM_SIZE*(0*NUM_SLOTS + 8)
    .lobytes sv_names + NM_SIZE*(0*NUM_SLOTS + 9)
    .lobytes sv_names + NM_SIZE*(0*NUM_SLOTS + 10)
    .lobytes sv_names + NM_SIZE*(0*NUM_SLOTS + 11)
    .lobytes sv_names + NM_SIZE*(0*NUM_SLOTS + 12)
    .lobytes sv_names + NM_SIZE*(0*NUM_SLOTS + 13)
    .lobytes sv_names + NM_SIZE*(0*NUM_SLOTS + 14)
    .lobytes sv_names + NM_SIZE*(0*NUM_SLOTS + 15)
style_hi: .hibytes st_chord, st_up, st_down, st_ud, st_rnd, st_oct, st_gate
    .hibytes sv_names + NM_SIZE*(0*NUM_SLOTS + 0)
    .hibytes sv_names + NM_SIZE*(0*NUM_SLOTS + 1)
    .hibytes sv_names + NM_SIZE*(0*NUM_SLOTS + 2)
    .hibytes sv_names + NM_SIZE*(0*NUM_SLOTS + 3)
    .hibytes sv_names + NM_SIZE*(0*NUM_SLOTS + 4)
    .hibytes sv_names + NM_SIZE*(0*NUM_SLOTS + 5)
    .hibytes sv_names + NM_SIZE*(0*NUM_SLOTS + 6)
    .hibytes sv_names + NM_SIZE*(0*NUM_SLOTS + 7)
    .hibytes sv_names + NM_SIZE*(0*NUM_SLOTS + 8)
    .hibytes sv_names + NM_SIZE*(0*NUM_SLOTS + 9)
    .hibytes sv_names + NM_SIZE*(0*NUM_SLOTS + 10)
    .hibytes sv_names + NM_SIZE*(0*NUM_SLOTS + 11)
    .hibytes sv_names + NM_SIZE*(0*NUM_SLOTS + 12)
    .hibytes sv_names + NM_SIZE*(0*NUM_SLOTS + 13)
    .hibytes sv_names + NM_SIZE*(0*NUM_SLOTS + 14)
    .hibytes sv_names + NM_SIZE*(0*NUM_SLOTS + 15)

bitmask:      .byte $80, $40, $20, $10, $08, $04, $02, $01
gate_pattern: .byte %10110101, %10110110    ; 16-step trance gate

pa_soft:  .byte "SOFT", 0
pa_brt:   .byte "BRIGHT", 0
pa_nas:   .byte "NASAL", 0
pa_pl:    .byte "PLUCK", 0
pa_org:   .byte "STRINGS", 0
pa_cho:   .byte "CHORUS", 0
pa_swp:   .byte "SWEEP", 0
pa_vib:   .byte "VIBRATO", 0
pa_blp:   .byte "BLIP", 0
pa_las:   .byte "LASER", 0
pa_wob:   .byte "WOBBLE", 0
pa_drm:   .byte "DREAM", 0
patch_lo: .lobytes pa_soft, pa_brt, pa_nas, pa_pl, pa_org, pa_cho, pa_swp, pa_vib, pa_blp, pa_las, pa_wob, pa_drm
    .lobytes sv_names + NM_SIZE*(4*NUM_SLOTS + 0)
    .lobytes sv_names + NM_SIZE*(4*NUM_SLOTS + 1)
    .lobytes sv_names + NM_SIZE*(4*NUM_SLOTS + 2)
    .lobytes sv_names + NM_SIZE*(4*NUM_SLOTS + 3)
    .lobytes sv_names + NM_SIZE*(4*NUM_SLOTS + 4)
    .lobytes sv_names + NM_SIZE*(4*NUM_SLOTS + 5)
    .lobytes sv_names + NM_SIZE*(4*NUM_SLOTS + 6)
    .lobytes sv_names + NM_SIZE*(4*NUM_SLOTS + 7)
    .lobytes sv_names + NM_SIZE*(4*NUM_SLOTS + 8)
    .lobytes sv_names + NM_SIZE*(4*NUM_SLOTS + 9)
    .lobytes sv_names + NM_SIZE*(4*NUM_SLOTS + 10)
    .lobytes sv_names + NM_SIZE*(4*NUM_SLOTS + 11)
    .lobytes sv_names + NM_SIZE*(4*NUM_SLOTS + 12)
    .lobytes sv_names + NM_SIZE*(4*NUM_SLOTS + 13)
    .lobytes sv_names + NM_SIZE*(4*NUM_SLOTS + 14)
    .lobytes sv_names + NM_SIZE*(4*NUM_SLOTS + 15)
patch_hi: .hibytes pa_soft, pa_brt, pa_nas, pa_pl, pa_org, pa_cho, pa_swp, pa_vib, pa_blp, pa_las, pa_wob, pa_drm
    .hibytes sv_names + NM_SIZE*(4*NUM_SLOTS + 0)
    .hibytes sv_names + NM_SIZE*(4*NUM_SLOTS + 1)
    .hibytes sv_names + NM_SIZE*(4*NUM_SLOTS + 2)
    .hibytes sv_names + NM_SIZE*(4*NUM_SLOTS + 3)
    .hibytes sv_names + NM_SIZE*(4*NUM_SLOTS + 4)
    .hibytes sv_names + NM_SIZE*(4*NUM_SLOTS + 5)
    .hibytes sv_names + NM_SIZE*(4*NUM_SLOTS + 6)
    .hibytes sv_names + NM_SIZE*(4*NUM_SLOTS + 7)
    .hibytes sv_names + NM_SIZE*(4*NUM_SLOTS + 8)
    .hibytes sv_names + NM_SIZE*(4*NUM_SLOTS + 9)
    .hibytes sv_names + NM_SIZE*(4*NUM_SLOTS + 10)
    .hibytes sv_names + NM_SIZE*(4*NUM_SLOTS + 11)
    .hibytes sv_names + NM_SIZE*(4*NUM_SLOTS + 12)
    .hibytes sv_names + NM_SIZE*(4*NUM_SLOTS + 13)
    .hibytes sv_names + NM_SIZE*(4*NUM_SLOTS + 14)
    .hibytes sv_names + NM_SIZE*(4*NUM_SLOTS + 15)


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
c_5:     .byte "5", 0
.define SUF s_empty, c_6, c_7, c_maj7, c_m, c_m6, c_m7, c_mM7, c_dim, c_dim7, c_m7b5, c_dim7, c_aug, c_aug, c_aug7, c_augM7, c_sus4, c_sus4, c_sus4, c_sus4, c_5, c_5, c_5, c_5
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
n_5:    .byte "5", 0
.define NSUF s_empty, n_6, n_7, n_M7, s_empty, n_6, n_7, n_M7, n_o, n_o7, n_h7, n_o7, n_p, n_p, n_p7, n_pM7, n_sus, n_sus, n_sus, n_sus, n_5, n_5, n_5, n_5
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

.include "apps.s"

.segment "DPCM"
    .incbin "dpcm.bin"

.segment "VECTORS"
    .addr nmi, reset, irq

.segment "CHARS"
    .incbin "chr.bin"
