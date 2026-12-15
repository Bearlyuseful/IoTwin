#ifndef IOTWIN_EL_SCHEMATIC_H
#define IOTWIN_EL_SCHEMATIC_H

/**
 * @file el_schematic.h
 * @brief A simple SVG schematic of an installation (training product 4).
 *
 * Devices become labelled boxes in a grid, their terminals small circles on
 * the box edge, connections polylines (cables dashed). The layout is
 * deterministic: the same installation always yields the same picture.
 */

#include <stdbool.h>
#include <stddef.h>

#include "elsim.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Writes the SVG into @p out; false when the buffer is too small. */
bool el_schematic_svg(const ElModel* model, char* out, size_t out_size);

/** @brief Writes the SVG to @p path. */
bool el_schematic_svg_file(const ElModel* model, const char* path);

#ifdef __cplusplus
}
#endif

#endif /* IOTWIN_EL_SCHEMATIC_H */
