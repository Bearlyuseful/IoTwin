// Schematic (product 4): the installation description becomes a picture.

#include <catch2/catch_all.hpp>

#include <cstring>
#include <string>

#include "el_install.h"
#include "el_schematic.h"

TEST_CASE("Schematic: the demo flat yields an SVG with every device id", "[schematic]") {
  ElModel m{};
  el_model_init(&m);
  char error[160];
  REQUIRE(el_load_installation(&m, IOTWIN_DATA_DIR "/installations/demo-flat.json", IOTWIN_DATA_DIR "/components",
                               error, sizeof(error)));
  std::string svg;
  svg.resize(1 << 16);
  REQUIRE(el_schematic_svg(&m, svg.data(), svg.size()));
  svg.resize(std::strlen(svg.c_str()));
  CHECK(svg.compare(0, 4, "<svg") == 0);
  CHECK(svg.find("lamp") != std::string::npos);
  CHECK(svg.find("kettle") != std::string::npos);
  CHECK(svg.find("</svg>") != std::string::npos);
  el_model_free(&m);
}

TEST_CASE("Schematic: a too small buffer is refused", "[schematic]") {
  ElModel m{};
  el_model_init(&m);
  char error[160];
  REQUIRE(el_load_installation(&m, IOTWIN_DATA_DIR "/installations/demo-flat.json", IOTWIN_DATA_DIR "/components",
                               error, sizeof(error)));
  char tiny[8];
  CHECK_FALSE(el_schematic_svg(&m, tiny, sizeof(tiny)));
  el_model_free(&m);
}
