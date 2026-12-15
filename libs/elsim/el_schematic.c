#include "el_schematic.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCHEM_COLS 4
#define SCHEM_W 150
#define SCHEM_H 90
#define SCHEM_BOX_W 120
#define SCHEM_BOX_H 36
#define SCHEM_MARGIN 40

static int emit(char* out, size_t out_size, const char* fmt, ...) {
  if (out == NULL || out_size == 0) {
    return -1;
  }
  va_list args;
  va_start(args, fmt);
  const int n = vsnprintf(out, out_size, fmt, args);
  va_end(args);
  return n < 0 || (size_t)n >= out_size ? -1 : n;
}

/* Terminal point of device d, terminal t: bottom edge, spread over the box. */
static void terminal_point(const ElModel* model, int d, int t, double* x, double* y) {
  (void)model;
  const int row = d / SCHEM_COLS;
  const int col = d % SCHEM_COLS;
  const double bx = SCHEM_MARGIN + col * SCHEM_W;
  const double by = SCHEM_MARGIN + row * SCHEM_H;
  const int count = el_terminal_count(model->devices[d].type);
  const double step = count > 1 ? (double)SCHEM_BOX_W / (count + 1) : 0.0;
  *x = bx + step * (t + 1);
  *y = by + SCHEM_BOX_H;
}

bool el_schematic_svg(const ElModel* model, char* out, size_t out_size) {
  if (model == NULL) {
    return false;
  }
  const int rows = (int)(model->device_count + SCHEM_COLS - 1) / SCHEM_COLS;
  const double width = SCHEM_MARGIN * 2 + SCHEM_COLS * SCHEM_W;
  const double height = SCHEM_MARGIN * 2 + (rows > 0 ? rows : 1) * SCHEM_H;
  if (emit(out, out_size, "<svg xmlns=\"http://www.w3.org/2000/svg\" "
                          "width=\"%.0f\" height=\"%.0f\" "
                          "viewBox=\"0 0 %.0f %.0f\">\n",
           width, height, width, height) < 0) {
    return false;
  }
  size_t pos = strlen(out);
  for (size_t i = 0; i < model->device_count; i++) {
    const double bx = SCHEM_MARGIN + (int)(i % SCHEM_COLS) * SCHEM_W;
    const double by = SCHEM_MARGIN + (int)(i / SCHEM_COLS) * SCHEM_H;
    const int n = emit(out + pos, out_size - pos,
                       "  <rect x=\"%.0f\" y=\"%.0f\" width=\"%d\" height=\"%d\" "
                       "fill=\"#eef\" stroke=\"#336\"/>\n"
                       "  <text x=\"%.0f\" y=\"%.0f\" font-size=\"11\">%s (%s)</text>\n",
                       bx, by, SCHEM_BOX_W, SCHEM_BOX_H, bx + 4, by + 14, model->devices[i].id,
                       el_device_type_name(model->devices[i].type));
    if (n < 0) {
      return false;
    }
    pos += (size_t)n;
  }
  for (size_t k = 0; k < model->connection_count; k++) {
    const ElConnection* c = &model->connections[k];
    if (c->a < 0 || c->b < 0) {
      continue;
    }
    /* Find the devices that own these nodes (terminals belong to devices). */
    int da = -1, db = -1, ta = -1, tb = -1;
    for (size_t i = 0; i < model->device_count; i++) {
      const int count = el_terminal_count(model->devices[i].type);
      for (int t = 0; t < count; t++) {
        if (model->devices[i].first_node + t == c->a) {
          da = (int)i;
          ta = t;
        }
        if (model->devices[i].first_node + t == c->b) {
          db = (int)i;
          tb = t;
        }
      }
    }
    double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    if (da >= 0) {
      terminal_point(model, da, ta, &x1, &y1);
    }
    if (db >= 0) {
      terminal_point(model, db, tb, &x2, &y2);
    }
    const int n = emit(out + pos, out_size - pos, "  <line x1=\"%.0f\" y1=\"%.0f\" x2=\"%.0f\" y2=\"%.0f\" "
                                                  "stroke=\"%s\" stroke-width=\"1.5\"/>\n",
                       x1, y1, x2, y2, c->cable >= 0 ? "#a60" : "#363");
    if (n < 0) {
      return false;
    }
    pos += (size_t)n;
  }
  return emit(out + pos, out_size - pos, "</svg>\n") >= 0;
}

bool el_schematic_svg_file(const ElModel* model, const char* path) {
  char* buffer = malloc(1u << 20);
  if (buffer == NULL) {
    return false;
  }
  bool ok = el_schematic_svg(model, buffer, 1u << 20);
  if (ok) {
    FILE* file = fopen(path, "wb");
    if (file == NULL) {
      ok = false;
    } else {
      fputs(buffer, file);
      if (fclose(file) != 0) {
        ok = false;
      }
    }
  }
  free(buffer);
  return ok;
}
