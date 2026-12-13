// Three swipeable round screens: Brew, Beans, Grinder. The knob acts on the
// screen that is showing. Nothing here is needed to pull a shot: the machine's
// own buttons always work; this is a remote for adjusting and monitoring.
#include "ui.h"

#include <ArduinoJson.h>

#include "bidi_knob.h"
#include "display.h"
#include "link.h"

static const lv_color_t ACC = lv_color_hex(0xD9893B), MUT = lv_color_hex(0x8A7D72), BAD = lv_color_hex(0xE5534B),
                        GOOD = lv_color_hex(0x6FBF73);

static lv_obj_t* tv;
static lv_obj_t *tBrew, *tBeans, *tGrind;
// Brew
static lv_obj_t *arc, *lTemp, *lSet, *lState, *lShot, *lPres, *btnReset;
// Beans
static lv_obj_t *roller, *lBeanHint;
// Grinder
static lv_obj_t *lPos, *lTarget, *lGState, *lGHint, *btnGrind, *lBtnGrind;

static uint32_t lastSeq = 0xFFFFFFFF;
static float pendingSetpoint = NAN;
static uint32_t pendingSetpointAt = 0;
static float pendingNudge = 0;
static uint32_t lastNudgeSend = 0;
static knob::Accel grindAccel(0.02f, 25.0f);  // 0.02 turn per slow detent, up to 0.5 when spun

static lv_obj_t* label(lv_obj_t* parent, const lv_font_t* font, lv_color_t col, lv_align_t align, int x, int y) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, col, 0);
  lv_obj_align(l, align, x, y);
  lv_label_set_text(l, "");
  return l;
}

static void onPowerLongPress(lv_event_t*) {
  JsonDocument a;
  a["on"] = gLelit.state == "STANDBY";
  lelitCmd("power", a);
  displayHaptic(47);  // buzz
}

static void onResetFault(lv_event_t*) {
  JsonDocument a;
  lelitCmd("reset_fault", a);
}

static void onBeanClick(lv_event_t*) {
  if (gBeans.empty()) return;
  const uint16_t i = lv_roller_get_selected(roller);
  if (i >= gBeans.size()) return;
  JsonDocument a;
  a["name"] = gBeans[i].name;
  lelitCmd("select_bean", a);  // controller sets brew temp and moves the grinder
  displayHaptic(10);
}

static void onGrindLongPress(lv_event_t*) {
  if (gLelit.bean.isEmpty() || isnan(gGrinder.position)) return;
  linkSaveBeanGrind(gLelit.bean, gGrinder.position);
  lv_label_set_text_fmt(lGHint, "Saved to %s", gLelit.bean.c_str());
  displayHaptic(10);
}

static void onGrindClick(lv_event_t*) {
  if (!gGrinder.busy) return;
  JsonDocument a;
  grinderCmd("stop", a);
}

static const BeanInfo* activeBean() {
  for (const auto& b : gBeans)
    if (b.name == gLelit.bean) return &b;
  return nullptr;
}

// Grind the active bean's dose (moving to its grind position first).
static void onGrindDose(lv_event_t*) {
  JsonDocument a;
  if (gGrinder.dosing) {
    grinderCmd("grind_stop", a);
    return;
  }
  const BeanInfo* b = activeBean();
  if (!b) return;
  if (b->doseG > 0) a["grams"] = b->doseG;
  else if (b->doseS > 0) a["seconds"] = b->doseS;
  else return;
  if (!isnan(b->grind)) a["position"] = b->grind;
  grinderCmd("grind", a);
  displayHaptic(10);
}

static void buildBrew() {
  arc = lv_arc_create(tBrew);
  lv_obj_set_size(arc, 330, 330);
  lv_obj_center(arc);
  lv_arc_set_bg_angles(arc, 135, 45);
  lv_arc_set_range(arc, 200, 1500);  // 20..150 degC x10
  lv_obj_remove_style(arc, nullptr, LV_PART_KNOB);
  lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_color(arc, ACC, LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(arc, 14, LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(arc, 14, LV_PART_MAIN);
  lv_obj_set_style_arc_color(arc, lv_color_hex(0x2A231D), LV_PART_MAIN);

  lState = label(tBrew, &lv_font_montserrat_20, MUT, LV_ALIGN_CENTER, 0, -88);
  lTemp = label(tBrew, &lv_font_montserrat_48, lv_color_white(), LV_ALIGN_CENTER, 0, -20);
  lSet = label(tBrew, &lv_font_montserrat_28, ACC, LV_ALIGN_CENTER, 0, 34);
  lShot = label(tBrew, &lv_font_montserrat_28, lv_color_white(), LV_ALIGN_CENTER, 0, 80);
  lPres = label(tBrew, &lv_font_montserrat_14, MUT, LV_ALIGN_CENTER, 0, 118);

  btnReset = lv_btn_create(tBrew);
  lv_obj_align(btnReset, LV_ALIGN_CENTER, 0, 85);
  lv_obj_set_style_bg_color(btnReset, BAD, 0);
  lv_label_set_text(lv_label_create(btnReset), "Reset fault");
  lv_obj_add_event_cb(btnReset, onResetFault, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_flag(btnReset, LV_OBJ_FLAG_HIDDEN);

  lv_obj_add_event_cb(tBrew, onPowerLongPress, LV_EVENT_LONG_PRESSED, nullptr);
}

static void buildBeans() {
  label(tBeans, &lv_font_montserrat_20, MUT, LV_ALIGN_TOP_MID, 0, 40);
  lv_label_set_text(lv_obj_get_child(tBeans, 0), "Beans");
  roller = lv_roller_create(tBeans);
  lv_obj_set_width(roller, 260);
  lv_roller_set_visible_row_count(roller, 4);
  lv_obj_center(roller);
  lv_obj_set_style_text_font(roller, &lv_font_montserrat_20, 0);
  lv_obj_set_style_bg_color(roller, ACC, LV_PART_SELECTED);
  lv_obj_add_event_cb(roller, onBeanClick, LV_EVENT_SHORT_CLICKED, nullptr);
  lBeanHint = label(tBeans, &lv_font_montserrat_14, MUT, LV_ALIGN_BOTTOM_MID, 0, -45);
}

static void buildGrind() {
  lGState = label(tGrind, &lv_font_montserrat_20, MUT, LV_ALIGN_CENTER, 0, -88);
  lPos = label(tGrind, &lv_font_montserrat_48, lv_color_white(), LV_ALIGN_CENTER, 0, -20);
  lTarget = label(tGrind, &lv_font_montserrat_20, ACC, LV_ALIGN_CENTER, 0, 34);
  lGHint = label(tGrind, &lv_font_montserrat_14, MUT, LV_ALIGN_CENTER, 0, 120);
  btnGrind = lv_btn_create(tGrind);
  lv_obj_align(btnGrind, LV_ALIGN_CENTER, 0, 80);
  lv_obj_set_style_bg_color(btnGrind, ACC, 0);
  lBtnGrind = lv_label_create(btnGrind);
  lv_label_set_text(lBtnGrind, "Grind dose");
  lv_obj_add_event_cb(btnGrind, onGrindDose, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_flag(tGrind, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(tGrind, onGrindLongPress, LV_EVENT_LONG_PRESSED, nullptr);
  lv_obj_add_event_cb(tGrind, onGrindClick, LV_EVENT_SHORT_CLICKED, nullptr);
}

void uiBegin() {
  lv_obj_t* scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, lv_color_hex(0x16120F), 0);
  tv = lv_tileview_create(scr);
  lv_obj_set_style_bg_opa(tv, LV_OPA_TRANSP, 0);
  lv_obj_set_scrollbar_mode(tv, LV_SCROLLBAR_MODE_OFF);
  tBrew = lv_tileview_add_tile(tv, 0, 0, LV_DIR_RIGHT);
  tBeans = lv_tileview_add_tile(tv, 1, 0, LV_DIR_LEFT | LV_DIR_RIGHT);
  tGrind = lv_tileview_add_tile(tv, 2, 0, LV_DIR_LEFT);
  buildBrew();
  buildBeans();
  buildGrind();
}

// ------------------------------------------------------------------ knob
void uiKnob(int dir) {
  displayWake();
  displayHaptic(1);
  lv_obj_t* active = lv_tileview_get_tile_act(tv);
  const uint32_t now = millis();
  if (active == tBrew) {
    if (isnan(pendingSetpoint)) pendingSetpoint = isnan(gLelit.setpoint) ? 93.0f : gLelit.setpoint;
    pendingSetpoint = constrain(pendingSetpoint + 0.5f * dir, 80.0f, 105.0f);
    pendingSetpointAt = now;
    lastSeq = 0xFFFFFFFF;  // force redraw
  } else if (active == tBeans) {
    int sel = (int)lv_roller_get_selected(roller) + dir;
    const int n = (int)lv_roller_get_option_cnt(roller);
    if (n > 0) lv_roller_set_selected(roller, constrain(sel, 0, n - 1), LV_ANIM_ON);
  } else if (active == tGrind) {
    pendingNudge += grindAccel.step(dir, now);
  }
}

static void flushPending() {
  const uint32_t now = millis();
  // Send the setpoint once the knob has been still for 400 ms.
  if (!isnan(pendingSetpoint) && now - pendingSetpointAt > 400) {
    JsonDocument a;
    a["brew"] = pendingSetpoint;
    lelitCmd("setpoint", a);
    pendingSetpoint = NAN;
  }
  // Grinder nudges are coalesced to at most 10 per second.
  if (pendingNudge != 0 && now - lastNudgeSend > 100) {
    JsonDocument a;
    a["delta"] = pendingNudge;
    grinderCmd("nudge", a);
    pendingNudge = 0;
    lastNudgeSend = now;
  }
}

// ------------------------------------------------------------------ refresh
static String rollerOptions;

static void refresh() {
  // Brew
  if (gSetupMode) {
    lv_label_set_text(lState, "SETUP");
    lv_label_set_text(lTemp, "Wi-Fi");
    lv_label_set_text(lSet, "espKnob-setup");
    return;
  }
  if (!gLelit.online) {
    lv_label_set_text(lState, "searching");
    lv_label_set_text(lTemp, "--.-");
  } else {
    lv_label_set_text(lState, gLelit.autotuning               ? "AUTOTUNE"
                              : gLelit.fault.length()         ? "STOCK THERMOSTATS"
                              : gLelit.stockHeater            ? "STOCK"
                                                              : gLelit.state.c_str());
    lv_obj_set_style_text_color(lState, gLelit.fault.length() ? BAD : gLelit.state == "READY" ? GOOD : MUT, 0);
    if (isnan(gLelit.temp)) lv_label_set_text(lTemp, "ERR");
    else lv_label_set_text_fmt(lTemp, "%.1f°", gLelit.temp);
    if (!isnan(gLelit.temp)) lv_arc_set_value(arc, (int16_t)(gLelit.temp * 10));
  }
  const float sp = !isnan(pendingSetpoint) ? pendingSetpoint : gLelit.setpoint;
  if (isnan(sp)) lv_label_set_text(lSet, "");
  else lv_label_set_text_fmt(lSet, "%s%.1f°", isnan(pendingSetpoint) ? "" : "> ", sp);
  const bool brewing = gLelit.state == "BREWING";
  if (brewing || gLelit.shotMs) lv_label_set_text_fmt(lShot, "%.1f s", gLelit.shotMs / 1000.0f);
  else lv_label_set_text(lShot, "");
  if (brewing && !isnan(gLelit.brewTemp))
    lv_label_set_text_fmt(lPres, "water %.1f°  •  %.1f bar", gLelit.brewTemp, gLelit.pressure);
  else
    lv_label_set_text_fmt(lPres, "%.1f bar  •  hold to %s", gLelit.pressure,
                          gLelit.state == "STANDBY" ? "turn on" : "standby");
  if (gLelit.fault.length()) {
    lv_obj_clear_flag(btnReset, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(lShot, "");
  } else {
    lv_obj_add_flag(btnReset, LV_OBJ_FLAG_HIDDEN);
  }

  // Beans
  String opts;
  int activeIdx = -1;
  for (size_t i = 0; i < gBeans.size(); i++) {
    if (i) opts += "\n";
    opts += gBeans[i].name;
    if (gBeans[i].name == gLelit.bean) activeIdx = (int)i;
  }
  if (opts.isEmpty()) opts = gLelit.online ? "(add beans in the web app)" : "(controller offline)";
  if (opts != rollerOptions) {
    rollerOptions = opts;
    lv_roller_set_options(roller, opts.c_str(), LV_ROLLER_MODE_NORMAL);
    if (activeIdx >= 0) lv_roller_set_selected(roller, activeIdx, LV_ANIM_OFF);
  }
  const uint16_t sel = lv_roller_get_selected(roller);
  if (sel < gBeans.size()) {
    const BeanInfo& b = gBeans[sel];
    if (isnan(b.grind)) lv_label_set_text_fmt(lBeanHint, "%.1f°  •  tap to use", b.brewTemp);
    else lv_label_set_text_fmt(lBeanHint, "%.1f°  •  grind %.2f  •  tap to use", b.brewTemp, b.grind);
  }

  // Grinder
  if (!gGrinder.online) {
    lv_label_set_text(lGState, "grinder offline");
    lv_obj_add_flag(btnGrind, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(lPos, "--");
    lv_label_set_text(lTarget, "");
  } else {
    lv_label_set_text(lGState, gGrinder.error.length() ? gGrinder.error.c_str()
                               : !gGrinder.homed    ? "set zero first"
                               : gGrinder.busy      ? "moving • tap to stop"
                                                    : "grind");
    lv_label_set_text_fmt(lPos, "%.2f", gGrinder.position);
    if (gGrinder.busy && !isnan(gGrinder.target)) lv_label_set_text_fmt(lTarget, "> %.2f", gGrinder.target);
    else lv_label_set_text(lTarget, "turns");
    const BeanInfo* ab = activeBean();
    const bool hasDose = ab && (ab->doseS > 0 || ab->doseG > 0);
    if (gGrinder.dosing) {
      lv_obj_clear_flag(btnGrind, LV_OBJ_FLAG_HIDDEN);
      lv_label_set_text(lBtnGrind, "Stop");
      if (gGrinder.doseMode == "weight" && !isnan(gGrinder.doseWeight))
        lv_label_set_text_fmt(lTarget, "%.1f / %.1f g", gGrinder.doseWeight, gGrinder.doseTarget);
      else
        lv_label_set_text_fmt(lTarget, "%.1f / %.1f s", gGrinder.doseElapsed, gGrinder.doseTarget);
    } else if (hasDose && gGrinder.homed) {
      lv_obj_clear_flag(btnGrind, LV_OBJ_FLAG_HIDDEN);
      if (ab->doseG > 0) lv_label_set_text_fmt(lBtnGrind, "Grind %.1f g", ab->doseG);
      else lv_label_set_text_fmt(lBtnGrind, "Grind %.1f s", ab->doseS);
    } else {
      lv_obj_add_flag(btnGrind, LV_OBJ_FLAG_HIDDEN);
    }
    if (!gLelit.bean.isEmpty() && strncmp(lv_label_get_text(lGHint), "Saved", 5) != 0)
      lv_label_set_text_fmt(lGHint, "hold to save to %s", gLelit.bean.c_str());
  }
}

void uiLoop() {
  flushPending();
  if (gModelSeq != lastSeq) {
    lastSeq = gModelSeq;
    refresh();
  }
}
