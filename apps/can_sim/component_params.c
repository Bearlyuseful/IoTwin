#include "component_params.h"

#include "json.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static void report(char* err, size_t err_size, const char* format, const char* detail) {
  if (err != NULL && err_size > 0) {
    snprintf(err, err_size, "%s: %s", format, detail);
  }
}

/* "generic.fan-12v" -> "generic-fan-12v.json" */
static void component_id_to_filename(const char* id, char* out, size_t out_size) {
  size_t j = 0;
  for (size_t i = 0; id[i] != '\0' && j + 5 < out_size; i++) {
    out[j++] = (id[i] == '.') ? '-' : id[i];
  }
  out[j++] = '.';
  out[j++] = 'j';
  out[j++] = 's';
  out[j++] = 'o';
  out[j++] = 'n';
  out[j] = '\0';
}

bool component_params_find_file(const char* dir, const char* component_id, char* path_out,
                                size_t path_size, char* err, size_t err_size) {
  if (dir == NULL || dir[0] == '\0' || component_id == NULL || component_id[0] == '\0') {
    report(err, err_size, "invalid component lookup", "directory and id must not be empty");
    return false;
  }

  char name[128];
  component_id_to_filename(component_id, name, sizeof(name));

  char candidate[COMPONENT_PATH_MAX];
  FILE* file = NULL;

  snprintf(candidate, sizeof(candidate), "%s/%s", dir, name);
  file = fopen(candidate, "rb");
  if (file != NULL) {
    fclose(file);
    snprintf(path_out, path_size, "%s", candidate);
    return true;
  }

  DIR* entries = opendir(dir);
  if (entries != NULL) {
    struct dirent* entry;
    while ((entry = readdir(entries)) != NULL) {
      if (entry->d_name[0] == '.') {
        continue;
      }
      snprintf(candidate, sizeof(candidate), "%s/%s/%s", dir, entry->d_name, name);
      file = fopen(candidate, "rb");
      if (file != NULL) {
        fclose(file);
        closedir(entries);
        snprintf(path_out, path_size, "%s", candidate);
        return true;
      }
    }
    closedir(entries);
  }

  char message[256];
  snprintf(message, sizeof(message), "component '%s' not found in '%s' (looked for '%s')", component_id, dir, name);
  report(err, err_size, "component file missing", message);
  return false;
}

/* The "parameters" object of a component file, NULL when missing or invalid. */
static const JsonValue* component_parameters(JsonValue* root, char* err, size_t err_size) {
  const JsonValue* parameters = json_get(root, "parameters");
  if (parameters == NULL || json_size(parameters) == 0) {
    report(err, err_size, "component file has no parameters", "expected a \"parameters\" object");
    return NULL;
  }
  return parameters;
}

static double parameter(const JsonValue* parameters, const char* key, double fallback) {
  if (parameters == NULL) {
    return fallback;
  }
  return json_get_number(json_get(parameters, key), "value", fallback);
}

bool component_params_apply_fan(const char* json_path, PowerPath* path, char* err, size_t err_size) {
  char message[256];
  JsonValue* root = json_parse_file(json_path, message, sizeof(message));
  if (root == NULL) {
    report(err, err_size, json_path, message);
    return false;
  }
  const JsonValue* parameters = component_parameters(root, message, sizeof(message));

  bool ok = parameters != NULL;
  const double winding = parameter(parameters, "winding_ohm", 0.0);
  const double mech_time = parameter(parameters, "spin_up_time_s", 0.0);
  double running_current = parameter(parameters, "running_current", NAN);
  if (isnan(running_current)) {
    const double power = parameter(parameters, "rated_power", NAN);
    const double voltage = parameter(parameters, "rated_voltage", NAN);
    if (!isnan(power) && !isnan(voltage) && voltage > 0.0) {
      running_current = power / voltage;
    }
  }

  if (winding <= 0.0) {
    ok = false;
    report(err, err_size, json_path, "parameter \"winding_ohm\" missing or not positive");
  } else if (mech_time <= 0.0) {
    ok = false;
    report(err, err_size, json_path, "parameter \"spin_up_time_s\" missing or not positive");
  } else if (isnan(running_current) || running_current <= 0.0) {
    ok = false;
    report(err, err_size, json_path,
           "running current missing: need \"running_current\" or \"rated_power\" + \"rated_voltage\"");
  }

  if (ok) {
    path->motor.winding_ohm = winding;
    path->motor.mech_time_s = mech_time;
    /* Back-EMF so that the running current matches at the present supply. */
    const double loop = winding + path->supply.internal_ohm + path->wire_ohm;
    double back_emf = path->supply.open_circuit_v - running_current * loop;
    path->motor.back_emf_v = back_emf > 0.0 ? back_emf : 0.0;
  }
  json_free(root);
  return ok;
}

bool component_params_apply_fuse(const char* json_path, PowerPath* path, char* err, size_t err_size) {
  char message[256];
  JsonValue* root = json_parse_file(json_path, message, sizeof(message));
  if (root == NULL) {
    report(err, err_size, json_path, message);
    return false;
  }
  const JsonValue* parameters = component_parameters(root, message, sizeof(message));

  bool ok = parameters != NULL;
  const double melting = parameter(parameters, "melting_i2t", NAN);
  const double rated = parameter(parameters, "rated_a", NAN);
  const double cooling = parameter(parameters, "cooling_i2t", NAN);

  if (isnan(melting) || melting <= 0.0) {
    ok = false;
    report(err, err_size, json_path, "parameter \"melting_i2t\" missing or not positive");
  } else if (!isnan(rated) && rated <= 0.0) {
    ok = false;
    report(err, err_size, json_path, "parameter \"rated_a\" must be positive");
  } else if (!isnan(cooling) && cooling < 0.0) {
    ok = false;
    report(err, err_size, json_path, "parameter \"cooling_i2t\" must not be negative");
  } else {
    path->fuse.melting_i2t = melting;
    if (!isnan(rated)) {
      path->fuse.rated_a = rated;
    }
    if (!isnan(cooling)) {
      path->fuse.cooling_i2t = cooling;
    }
  }
  json_free(root);
  return ok;
}

bool component_params_apply_lamp(const char* json_path, PowerPath* path, char* err, size_t err_size) {
  char message[256];
  JsonValue* root = json_parse_file(json_path, message, sizeof(message));
  if (root == NULL) {
    report(err, err_size, json_path, message);
    return false;
  }
  const JsonValue* parameters = component_parameters(root, message, sizeof(message));

  bool ok = parameters != NULL;
  const double power = parameter(parameters, "rated_power", NAN);
  const double voltage = parameter(parameters, "rated_voltage", NAN);
  const double factor = parameter(parameters, "power_factor", 1.0);

  if (isnan(power) || power <= 0.0) {
    ok = false;
    report(err, err_size, json_path, "parameter \"rated_power\" missing or not positive");
  } else if (isnan(voltage) || voltage <= 0.0) {
    ok = false;
    report(err, err_size, json_path, "parameter \"rated_voltage\" missing or not positive");
  } else if (factor <= 0.0) {
    ok = false;
    report(err, err_size, json_path, "parameter \"power_factor\" must be positive");
  } else {
    path->load.rated_power_w = power;
    path->load.rated_voltage_v = voltage;
    path->load.power_factor = factor;
  }
  json_free(root);
  return ok;
}

bool component_params_apply_switch(const char* json_path, PowerPath* path, char* err, size_t err_size) {
  char message[256];
  JsonValue* root = json_parse_file(json_path, message, sizeof(message));
  if (root == NULL) {
    report(err, err_size, json_path, message);
    return false;
  }
  const JsonValue* parameters = component_parameters(root, message, sizeof(message));

  bool ok = parameters != NULL;
  const double limit = parameter(parameters, "current_limit_a", NAN);
  const double restart_s = parameter(parameters, "restart_time", NAN);

  if (isnan(limit) && isnan(restart_s)) {
    ok = false;
    report(err, err_size, json_path, "need at least one of \"current_limit_a\", \"restart_time\"");
  } else if (!isnan(limit) && limit <= 0.0) {
    ok = false;
    report(err, err_size, json_path, "parameter \"current_limit_a\" must be positive");
  } else if (!isnan(restart_s) && restart_s < 0.0) {
    ok = false;
    report(err, err_size, json_path, "parameter \"restart_time\" must not be negative");
  } else {
    if (!isnan(limit)) {
      path->output.current_limit_a = limit;
    }
    if (!isnan(restart_s)) {
      path->output.restart_ms = (uint32_t)(restart_s * 1000.0 + 0.5);
    }
  }
  json_free(root);
  return ok;
}
