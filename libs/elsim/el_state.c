#include "el_state.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json.h"

/* Appends text at pos, grows nothing: returns false when out of room. */
static bool append(char* out, size_t out_size, size_t* pos, const char* text) {
  const size_t n = strlen(text);
  if (*pos + n + 1 > out_size) {
    return false;
  }
  memcpy(out + *pos, text, n + 1);
  *pos += n;
  return true;
}

static bool appendf(char* out, size_t out_size, size_t* pos, const char* format, ...) {
  char piece[256];
  va_list args;
  va_start(args, format);
  const int n = vsnprintf(piece, sizeof(piece), format, args);
  va_end(args);
  if (n < 0 || (size_t)n >= sizeof(piece)) {
    return false;
  }
  return append(out, out_size, pos, piece);
}

bool el_state_save_json(const ElModel* model, char* out, size_t out_size) {
  size_t pos = 0;
  if (!appendf(out, out_size, &pos, "{\"format\":\"iotwin-state-1\",\"time_s\":%.6f,\"devices\":[", model->time_s)) {
    return false;
  }
  for (size_t i = 0; i < model->device_count; i++) {
    const ElDevice* d = &model->devices[i];
    if (!appendf(out, out_size, &pos, "%s{\"id\":\"%s\",\"on\":%s,\"tripped\":%s,\"heat\":%.9g,\"level\":%.9g}", i ? "," : "",
                 d->id, d->on ? "true" : "false", d->tripped ? "true" : "false", d->heat, d->level)) {
      return false;
    }
  }
  if (!append(out, out_size, &pos, "],\"cables\":[")) {
    return false;
  }
  for (size_t i = 0; i < model->cable_count; i++) {
    const ElCable* c = &model->cables[i];
    if (!appendf(out, out_size, &pos, "%s{\"id\":\"%s\",\"temperature_c\":%.9g,\"overheated\":%s}", i ? "," : "", c->id,
                 c->temperature_c, c->overheated ? "true" : "false")) {
      return false;
    }
  }
  if (!append(out, out_size, &pos, "],\"connections\":[")) {
    return false;
  }
  for (size_t i = 0; i < model->connection_count; i++) {
    const ElConnection* k = &model->connections[i];
    if (!appendf(out, out_size, &pos, "%s{\"id\":\"%s\",\"open\":%s}", i ? "," : "", k->id, k->open ? "true" : "false")) {
      return false;
    }
  }
  return append(out, out_size, &pos, "]}");
}

bool el_state_load_json(ElModel* model, const char* text, char* err, size_t err_size) {
  JsonValue* root = json_parse(text, err, err_size);
  if (root == NULL) {
    return false;
  }
  const JsonValue* format = json_get(root, "format");
  bool ok = format != NULL && format->type == JSON_STRING && strcmp(format->string, "iotwin-state-1") == 0;
  if (ok) {
    model->time_s = json_get_number(root, "time_s", model->time_s);
  }
  const JsonValue* devices = json_get(root, "devices");
  for (size_t i = 0; ok && i < json_size(devices); i++) {
    const JsonValue* d = json_at(devices, i);
    const char* id = json_get_string(d, "id", "");
    const int index = el_model_find_device(model, id);
    if (index < 0) {
      continue;
    }
    ElDevice* device = &model->devices[index];
    device->on = json_get_bool(d, "on", device->on);
    device->tripped = json_get_bool(d, "tripped", device->tripped);
    device->heat = json_get_number(d, "heat", device->heat);
    device->level = json_get_number(d, "level", device->level);
  }
  const JsonValue* cables = json_get(root, "cables");
  for (size_t i = 0; ok && i < json_size(cables); i++) {
    const JsonValue* c = json_at(cables, i);
    const char* id = json_get_string(c, "id", "");
    for (size_t k = 0; k < model->cable_count; k++) {
      if (strcmp(model->cables[k].id, id) == 0) {
        model->cables[k].temperature_c = json_get_number(c, "temperature_c", model->cables[k].temperature_c);
        model->cables[k].overheated = json_get_bool(c, "overheated", model->cables[k].overheated);
        break;
      }
    }
  }
  const JsonValue* connections = json_get(root, "connections");
  for (size_t i = 0; ok && i < json_size(connections); i++) {
    const JsonValue* k = json_at(connections, i);
    const char* id = json_get_string(k, "id", "");
    const int index = el_model_find_connection(model, id);
    if (index >= 0) {
      model->connections[index].open = json_get_bool(k, "open", model->connections[index].open);
    }
  }
  if (ok) {
    el_model_touch(model);
  }
  json_free(root);
  return ok;
}

bool el_state_save_file(const ElModel* model, const char* path) {
  char* buffer = malloc(1u << 20);
  if (buffer == NULL) {
    return false;
  }
  bool ok = el_state_save_json(model, buffer, 1u << 20);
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

bool el_state_load_file(ElModel* model, const char* path, char* err, size_t err_size) {
  FILE* file = fopen(path, "rb");
  if (file == NULL) {
    snprintf(err, err_size, "cannot open %s", path);
    return false;
  }
  char* text = malloc(1u << 20);
  bool ok = false;
  if (text == NULL) {
    if (err_size > 0) {
      snprintf(err, err_size, "out of memory");
    }
  } else {
    const size_t n = fread(text, 1, (1u << 20) - 1, file);
    text[n] = '\0';
    ok = el_state_load_json(model, text, err, err_size);
    free(text);
  }
  fclose(file);
  return ok;
}
