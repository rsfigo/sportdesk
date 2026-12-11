#pragma once
#include <lvgl.h>
#include "lay/lay_theme.h"

// Farben kommen aus dem Laufzeit-Theme (Editor -> Themes). Standardwerte siehe lay_theme_defaults().
#define COL_BG      (g_theme.bg)
#define COL_PANEL   (g_theme.panel)
#define COL_PANEL2  (g_theme.panel2)
#define COL_PANEL3  (g_theme.panel3)
#define COL_TEXT    (g_theme.text)
#define COL_DIM     (g_theme.dim)
#define COL_FB      (g_theme.fb)        // Fussball-Gruen
#define COL_LIVE    (g_theme.live)
#define COL_GP      (g_theme.gp)        // MotoGP-Rot
#define COL_WARN    (g_theme.warn)
#define COL_ERR     (g_theme.err)
#define COL_PIN     (g_theme.pin)
#define COL_PC      (g_theme.pc)        // PC-Blau
#define COL_CLAUDE  (g_theme.claude)    // Claude-Orange
#define COL_DISCORD (g_theme.discord)
#define COL_KEYS    (g_theme.keys)      // Shortcuts-Violett
#define COL_ACCENT  (g_theme.accent)

static const int TOP_H = 36, NAV_H = 40;
