#include "ocl/coloragent/coloragent.hpp"
#include "ocl/coloragent/coloragent_c.h"
#include "ocl/coloragent/detail/icc_lut.hpp"

#include "ocl/digest/digest.hpp"
#include "ocl/resource/resource_frame.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sstream>
#include <utility>
#include <variant>
#include <vector>

namespace {

#ifndef OCL_COLORAGENT_PROFILE_DIR
#define OCL_COLORAGENT_PROFILE_DIR ""
#endif

struct BuiltInProfileFixture {
  std::string_view filename;
  std::string_view token;
  std::string_view identity;
  std::string_view sha256;
  std::size_t byteLength = 0;
  std::string_view description;
};

std::array<BuiltInProfileFixture, 12> builtInProfileFixtures() {
  return { {
    {
      "srgb.icc",
      "srgb",
      "icc-3sJzRao8ySW6TFeth",
      "6139867fc98f8d0b60d3f2efa38e09ebf789c3a2fba1a0530f5a185911a3b3b9",
      572,
      "OCL sRGB v1"
    },
    {
      "srgb@linear.icc",
      "srgb@linear",
      "icc-4ps6HVzs8vmn7F9VQ",
      "92ea4a8b2a58154068aafb0b7b8b4f807113a0dbbaffc226b52572fb8600b706",
      520,
      "OCL sRGB Linear RGB v1"
    },
    {
      "adobe-rgb.icc",
      "adobe-rgb",
      "icc-3qhsBW4TNqETUkLnR",
      "dfd728fc0c34fd39d152bdfec2e1427ed09816209554d598e5182af6cd9116d6",
      512,
      "OCL Adobe RGB v1"
    },
    {
      "adobe-rgb@linear.icc",
      "adobe-rgb@linear",
      "icc-2Kx1zgp9cRdA8KGk6",
      "dc60aedada261373eee512de2cef0a705e9e02e1eae8b4ebacf54833a638e3fc",
      524,
      "OCL Adobe RGB Linear v1"
    },
    {
      "display-p3.icc",
      "display-p3",
      "icc-3wFpUVicbczN9FMFT",
      "195caf778d28c44979c497a76a0edcd8a83f86547f6267ca578dca2b9e0b2486",
      584,
      "OCL Display P3 v1"
    },
    {
      "display-p3@linear.icc",
      "display-p3@linear",
      "icc-hBomvQMi9CNFmvHQ",
      "68a162945e83638d741e06d8766665b584d4b99e89eff5392a4bb50f52309a5b",
      528,
      "OCL Display P3 Linear v1"
    },
    {
      "dci-p3.icc",
      "dci-p3",
      "icc-2yFbPEFxBxJYwwoJE",
      "18d124190db4fbe8c1cbf61f98638d1958a9293a39b0f7fd5bec7f2418f1399a",
      504,
      "OCL DCI-P3 v1"
    },
    {
      "dci-p3@linear.icc",
      "dci-p3@linear",
      "icc-4pDmtRSFfRmLo3wvA",
      "094efc827021155b58ecf64e2f74cf31dc802612b63aa08a1fcb0cd43aefeecc",
      520,
      "OCL DCI-P3 Linear v1"
    },
    {
      "rec2020@linear.icc",
      "rec2020@linear",
      "icc-5BaCJwZkHdBj1aZbP",
      "bae6d60e747ff5d69e750a66967c86d2f1f79c316eb555badc414c9dbd2215ab",
      524,
      "OCL Rec.2020 Linear RGB v1"
    },
    {
      "aces2065-1@linear.icc",
      "aces2065-1@linear",
      "icc-fnPYTUctS7kFuE5G",
      "2e46e5ab21860ae8607ec4c7d8c6c942e5d8f62455ce4ef58ee73739d188844b",
      536,
      "OCL ACES2065-1 Linear AP0 RGB v1"
    },
    {
      "aces-ap1@linear.icc",
      "aces-ap1@linear",
      "icc-jTtydGL3BWqFqCtL",
      "16acb3341358789cb016984c0c984a2b0c536719ad2f362228f265b0d5778be2",
      532,
      "OCL ACEScg Linear AP1 RGB v1"
    },
    {
      "romm@linear.icc",
      "romm@linear",
      "icc-3eWZbH7ZRKkmNg1tB",
      "0afac02f9c1c4dbab2535c8ad207050653a1f01a735c8f18916c2a2375d8e81a",
      520,
      "OCL ROMM Linear RGB v1"
    }
  } };
}

void expect(bool condition, const char* message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

void expectClose(double actual, double expected, double tolerance, const char* message) {
  if (std::abs(actual - expected) > tolerance) {
    std::ostringstream detail;
    detail << message << ": actual=" << actual << " expected=" << expected <<
      " tolerance=" << tolerance;
    throw std::runtime_error(detail.str());
  }
}

bool finiteVertex(const ocl::coloragent::ProfileGamutVertex& vertex) {
  return std::isfinite(vertex.x) && std::isfinite(vertex.y) && std::isfinite(vertex.z) &&
    std::isfinite(vertex.sourceR) && std::isfinite(vertex.sourceG) && std::isfinite(vertex.sourceB) &&
    std::isfinite(vertex.displayR) && std::isfinite(vertex.displayG) && std::isfinite(vertex.displayB);
}

void expectValidGamutMesh(
  const ocl::coloragent::ProfileGamutMesh& mesh,
  ocl::coloragent::ProfileGamutCoordinateSpace coordinateSpace,
  std::uint32_t grid,
  std::string_view identity
) {
  expect(mesh.identity == identity, "profile gamut mesh should retain profile identity");
  expect(mesh.coordinateSpace == coordinateSpace, "profile gamut mesh should report coordinate space");
  expect(mesh.gridPointsPerAxis == grid, "profile gamut mesh should report grid");
  expect(mesh.vertices.size() == 6 * grid * grid, "profile gamut mesh should contain six RGB cube faces");
  expect(mesh.triangles.size() == 6 * (grid - 1) * (grid - 1) * 2,
    "profile gamut mesh should triangulate each face cell");
  expect(mesh.outlineSegments.size() == 6 * 4 * (grid - 1), "profile gamut mesh should expose face outlines");
  expect(finiteVertex(mesh.bounds.minimum), "profile gamut mesh minimum bounds should be finite");
  expect(finiteVertex(mesh.bounds.maximum), "profile gamut mesh maximum bounds should be finite");
  expect(mesh.bounds.minimum.x <= mesh.bounds.maximum.x, "profile gamut mesh should expose x bounds");
  expect(mesh.bounds.minimum.y <= mesh.bounds.maximum.y, "profile gamut mesh should expose y bounds");
  expect(mesh.bounds.minimum.z <= mesh.bounds.maximum.z, "profile gamut mesh should expose z bounds");
  for(const auto& vertex : mesh.vertices) {
    expect(finiteVertex(vertex), "profile gamut mesh vertices should be finite");
    expect(vertex.x >= mesh.bounds.minimum.x - 0.000000001, "profile gamut mesh vertex should fit x bounds");
    expect(vertex.x <= mesh.bounds.maximum.x + 0.000000001, "profile gamut mesh vertex should fit x bounds");
    expect(vertex.y >= mesh.bounds.minimum.y - 0.000000001, "profile gamut mesh vertex should fit y bounds");
    expect(vertex.y <= mesh.bounds.maximum.y + 0.000000001, "profile gamut mesh vertex should fit y bounds");
    expect(vertex.z >= mesh.bounds.minimum.z - 0.000000001, "profile gamut mesh vertex should fit z bounds");
    expect(vertex.z <= mesh.bounds.maximum.z + 0.000000001, "profile gamut mesh vertex should fit z bounds");
    expect(vertex.sourceR >= -0.000000001 && vertex.sourceR <= 1.000000001,
      "profile gamut mesh vertex should expose source red cube coordinate");
    expect(vertex.sourceG >= -0.000000001 && vertex.sourceG <= 1.000000001,
      "profile gamut mesh vertex should expose source green cube coordinate");
    expect(vertex.sourceB >= -0.000000001 && vertex.sourceB <= 1.000000001,
      "profile gamut mesh vertex should expose source blue cube coordinate");
    expect(vertex.displayR >= -0.000000001 && vertex.displayR <= 1.000000001,
      "profile gamut mesh vertex should expose bounded display red");
    expect(vertex.displayG >= -0.000000001 && vertex.displayG <= 1.000000001,
      "profile gamut mesh vertex should expose bounded display green");
    expect(vertex.displayB >= -0.000000001 && vertex.displayB <= 1.000000001,
      "profile gamut mesh vertex should expose bounded display blue");
  }
  for(const auto& triangle : mesh.triangles) {
    expect(triangle.a < mesh.vertices.size(), "profile gamut mesh triangle should reference vertices");
    expect(triangle.b < mesh.vertices.size(), "profile gamut mesh triangle should reference vertices");
    expect(triangle.c < mesh.vertices.size(), "profile gamut mesh triangle should reference vertices");
  }
  for(const auto& segment : mesh.outlineSegments) {
    expect(segment.a < mesh.vertices.size(), "profile gamut mesh outline segment should reference vertices");
    expect(segment.b < mesh.vertices.size(), "profile gamut mesh outline segment should reference vertices");
  }
}

std::vector<std::uint8_t> readBinaryFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    throw std::runtime_error("failed to open binary file: " + path);
  }
  return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), {});
}

template<typename Fetch>
std::string cString(Fetch fetch) {
  const std::size_t len = fetch(nullptr, 0);
  std::vector<char> buffer(len + 1);
  const std::size_t confirmed = fetch(buffer.data(), buffer.size());
  expect(confirmed == len, "C ABI string length should be stable");
  return std::string(buffer.data(), len);
}

std::uint8_t hexValue(char value) {
  if (value >= '0' && value <= '9') return static_cast<std::uint8_t>(value - '0');
  if (value >= 'a' && value <= 'f') return static_cast<std::uint8_t>(10 + value - 'a');
  if (value >= 'A' && value <= 'F') return static_cast<std::uint8_t>(10 + value - 'A');
  throw std::invalid_argument("test hex digit is invalid");
}

std::vector<std::uint8_t> bytesOfHex(std::string_view value) {
  expect(value.size() % 2 == 0, "test hex string should have even length");
  std::vector<std::uint8_t> out;
  out.reserve(value.size() / 2);
  for (std::size_t index = 0; index < value.size(); index += 2) {
    out.push_back(static_cast<std::uint8_t>((hexValue(value[index]) << 4) | hexValue(value[index + 1])));
  }
  return out;
}

std::string readTextFile(const std::filesystem::path& path) {
  std::ifstream in(path);
  if (!in) {
    throw std::runtime_error("failed to open text file: " + path.string());
  }
  return std::string((std::istreambuf_iterator<char>(in)), {});
}

void colorProgramBoundaryExcludesAuthoredToolVocabulary() {
  const std::filesystem::path repoRoot =
    std::filesystem::path(__FILE__).parent_path().parent_path().parent_path().parent_path();
  const std::vector<std::filesystem::path> publicSurfaces{
    repoRoot / "cpp/coloragent/include/ocl/coloragent/coloragent.hpp",
    repoRoot / "cpp/coloragent/src/color_program.cpp"
  };
  const std::vector<std::string> forbidden{
    std::string("pic") + "tx",
    std::string("PIC") + "Tx",
    std::string("a") + "pict",
    std::string("a") + "PICT",
    std::string("rgbChannel") + "Levels",
    std::string("adaptiveRgb") + "Saturation",
    std::string("brightnessSource") + "Context",
    std::string("sourceContext") + "Buffer",
    std::string("source") + "-context"
  };
  for(const std::filesystem::path& path : publicSurfaces) {
    const std::string source = readTextFile(path);
    for(const std::string& term : forbidden) {
      expect(
        source.find(term) == std::string::npos,
        "ColorAgent public ColorProgram surface should not expose authored-tool vocabulary"
      );
    }
  }
}

ocl::coloragent::ColorProgramParameterRef appendTestParameter(
  ocl::coloragent::ColorProgram& program,
  std::string name,
  float value,
  ocl::coloragent::ColorProgramParameterBindingKind bindingKind =
    ocl::coloragent::ColorProgramParameterBindingKind::runtime
) {
  const auto index = static_cast<std::uint32_t>(program.parameters.size());
  program.parameters.push_back({ std::move(name), value, bindingKind });
  return { index };
}

ocl::coloragent::ColorProgramTripletParameterRefs appendTestTripletParameters(
  ocl::coloragent::ColorProgram& program,
  std::string_view prefix,
  std::array<float, 3> values,
  ocl::coloragent::ColorProgramParameterBindingKind bindingKind =
    ocl::coloragent::ColorProgramParameterBindingKind::runtime
) {
  return {{
    appendTestParameter(program, std::string(prefix) + ".x", values[0], bindingKind),
    appendTestParameter(program, std::string(prefix) + ".y", values[1], bindingKind),
    appendTestParameter(program, std::string(prefix) + ".z", values[2], bindingKind)
  }};
}

constexpr auto kTestColorTriplet = ocl::coloragent::ColorProgramValueKind::colorTriplet;
constexpr auto kTestNumericTriplet = ocl::coloragent::ColorProgramValueKind::numericTriplet;
constexpr auto kTestMaskTriplet = ocl::coloragent::ColorProgramValueKind::maskTriplet;
constexpr auto kTestRankTriplet = ocl::coloragent::ColorProgramValueKind::rankTriplet;

std::uint32_t readLeU32(const std::vector<std::uint8_t>& bytes, std::size_t offset) {
  return static_cast<std::uint32_t>(bytes.at(offset)) |
    (static_cast<std::uint32_t>(bytes.at(offset + 1)) << 8) |
    (static_cast<std::uint32_t>(bytes.at(offset + 2)) << 16) |
    (static_cast<std::uint32_t>(bytes.at(offset + 3)) << 24);
}

float readLeF32(const std::vector<std::uint8_t>& bytes, std::size_t offset) {
  const std::uint32_t value = readLeU32(bytes, offset);
  float out = 0.0f;
  std::memcpy(&out, &value, sizeof(out));
  return out;
}

std::string jsonString(std::string_view value) {
  std::string out = "\"";
  for (const char c : value) {
    switch (c) {
      case '\\':
        out += "\\\\";
        break;
      case '"':
        out += "\\\"";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        out += c;
        break;
    }
  }
  out += "\"";
  return out;
}

std::string byteArrayJson(std::span<const std::uint8_t> values) {
  std::ostringstream out;
  out << "[";
  for (std::size_t index = 0; index < values.size(); ++index) {
    if (index != 0) out << ", ";
    out << static_cast<unsigned>(values[index]);
  }
  out << "]";
  return out.str();
}

void expectFixtureContainsAll(
  const std::string& fixture,
  const std::vector<std::string>& needles,
  const char* message
) {
  std::vector<std::string> missing;
  for (const std::string& needle : needles) {
    if (fixture.find(needle) == std::string::npos) missing.push_back(needle);
  }
  if (!missing.empty()) {
    std::ostringstream detail;
    detail << message;
    for (const std::string& needle : missing) {
      detail << "\nmissing fixture token: " << needle;
    }
    throw std::runtime_error(detail.str());
  }
}

void writeTextFile(const std::filesystem::path& path, std::string_view text) {
  std::ofstream out(path);
  if (!out) {
    throw std::runtime_error("failed to write text file: " + path.string());
  }
  out << text;
}

std::filesystem::path copyProfileDirectory(std::string_view label) {
  const std::filesystem::path source = OCL_COLORAGENT_PROFILE_DIR;
  const std::filesystem::path target =
    std::filesystem::temp_directory_path() /
    ("ocl-icc-profile-test-" + std::string(label) + "-" + std::to_string(std::rand()));
  std::filesystem::create_directories(target);
  for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(source)) {
    if (entry.is_regular_file()) {
      std::filesystem::copy_file(
        entry.path(),
        target / entry.path().filename(),
        std::filesystem::copy_options::overwrite_existing
      );
    }
  }
  return target;
}

void replaceFirst(std::string& text, std::string_view oldValue, std::string_view newValue) {
  const std::size_t found = text.find(oldValue);
  if (found == std::string::npos) {
    throw std::runtime_error("test text did not contain expected value");
  }
  text.replace(found, oldValue.size(), newValue);
}

template <typename Function>
void expectThrows(Function function, const char* message) {
  try {
    function();
  } catch (const std::exception&) {
    return;
  }
  throw std::runtime_error(message);
}

void writeU32(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value) {
  bytes.at(offset) = static_cast<std::uint8_t>(value >> 24);
  bytes.at(offset + 1) = static_cast<std::uint8_t>(value >> 16);
  bytes.at(offset + 2) = static_cast<std::uint8_t>(value >> 8);
  bytes.at(offset + 3) = static_cast<std::uint8_t>(value);
}

void writeI32(std::vector<std::uint8_t>& bytes, std::size_t offset, std::int32_t value) {
  writeU32(bytes, offset, static_cast<std::uint32_t>(value));
}

void appendU16(std::vector<std::uint8_t>& bytes, std::uint16_t value) {
  bytes.push_back(static_cast<std::uint8_t>(value >> 8));
  bytes.push_back(static_cast<std::uint8_t>(value));
}

void appendU32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
  bytes.push_back(static_cast<std::uint8_t>(value >> 24));
  bytes.push_back(static_cast<std::uint8_t>(value >> 16));
  bytes.push_back(static_cast<std::uint8_t>(value >> 8));
  bytes.push_back(static_cast<std::uint8_t>(value));
}

void appendI32(std::vector<std::uint8_t>& bytes, std::int32_t value) {
  appendU32(bytes, static_cast<std::uint32_t>(value));
}

void writeFourcc(std::vector<std::uint8_t>& bytes, std::size_t offset, std::string_view fourcc) {
  expect(fourcc.size() == 4, "test fourcc should be four bytes");
  for (std::size_t index = 0; index < 4; ++index) {
    bytes.at(offset + index) = static_cast<std::uint8_t>(fourcc[index]);
  }
}

void appendFourcc(std::vector<std::uint8_t>& bytes, std::string_view fourcc) {
  expect(fourcc.size() == 4, "test fourcc should be four bytes");
  bytes.insert(bytes.end(), fourcc.begin(), fourcc.end());
}

void pad4(std::vector<std::uint8_t>& bytes) {
  while (bytes.size() % 4 != 0) {
    bytes.push_back(0);
  }
}

std::vector<std::uint8_t> descTag(std::string_view text) {
  std::vector<std::uint8_t> bytes;
  appendFourcc(bytes, "desc");
  appendU32(bytes, 0);
  appendU32(bytes, static_cast<std::uint32_t>(text.size() + 1));
  bytes.insert(bytes.end(), text.begin(), text.end());
  bytes.push_back(0);
  pad4(bytes);
  return bytes;
}

std::vector<std::uint8_t> textTag(std::string_view text) {
  std::vector<std::uint8_t> bytes;
  appendFourcc(bytes, "text");
  appendU32(bytes, 0);
  bytes.insert(bytes.end(), text.begin(), text.end());
  bytes.push_back(0);
  pad4(bytes);
  return bytes;
}

std::vector<std::uint8_t> xyzTag(std::int32_t x, std::int32_t y, std::int32_t z) {
  std::vector<std::uint8_t> bytes;
  appendFourcc(bytes, "XYZ ");
  appendU32(bytes, 0);
  appendI32(bytes, x);
  appendI32(bytes, y);
  appendI32(bytes, z);
  return bytes;
}

std::vector<std::uint8_t> gammaTag(double gamma) {
  std::vector<std::uint8_t> bytes;
  appendFourcc(bytes, "curv");
  appendU32(bytes, 0);
  appendU32(bytes, 1);
  appendU16(bytes, static_cast<std::uint16_t>(gamma * 256.0 + 0.5));
  pad4(bytes);
  return bytes;
}

std::vector<std::uint8_t> srgbParametricTag() {
  std::vector<std::uint8_t> bytes;
  appendFourcc(bytes, "para");
  appendU32(bytes, 0);
  appendU16(bytes, 4);
  appendU16(bytes, 0);
  appendI32(bytes, 157286);
  appendI32(bytes, 62119);
  appendI32(bytes, 3417);
  appendI32(bytes, 5072);
  appendI32(bytes, 2651);
  appendI32(bytes, 0);
  appendI32(bytes, 0);
  pad4(bytes);
  return bytes;
}

std::vector<std::uint8_t> rommParametricTag() {
  std::vector<std::uint8_t> bytes;
  appendFourcc(bytes, "para");
  appendU32(bytes, 0);
  appendU16(bytes, 3);
  appendU16(bytes, 0);
  appendI32(bytes, 0x0001cccd);
  appendI32(bytes, 0x00010000);
  appendI32(bytes, 0);
  appendI32(bytes, 0x00001000);
  appendI32(bytes, 0x00000080);
  pad4(bytes);
  return bytes;
}

std::vector<std::uint8_t> sf32Tag(const std::array<std::int32_t, 9>& values) {
  std::vector<std::uint8_t> bytes;
  appendFourcc(bytes, "sf32");
  appendU32(bytes, 0);
  for (std::int32_t value : values) {
    appendI32(bytes, value);
  }
  pad4(bytes);
  return bytes;
}

std::vector<std::uint8_t> identityChadTag() {
  return sf32Tag({
    0x00010000, 0, 0,
    0, 0x00010000, 0,
    0, 0, 0x00010000
  });
}

std::vector<std::uint8_t> d60ToD50ChadTag() {
  return sf32Tag({
    67778, 1104, -2454,
    1420, 65024, -833,
    -454, 741, 53295
  });
}

std::vector<std::uint8_t> iccWithTags(std::vector<std::pair<std::string, std::vector<std::uint8_t>>> tags) {
  std::vector<std::uint8_t> bytes(132 + tags.size() * 12, 0);
  writeFourcc(bytes, 4, "OCL ");
  writeU32(bytes, 8, 0x02400000);
  writeFourcc(bytes, 12, "mntr");
  writeFourcc(bytes, 16, "RGB ");
  writeFourcc(bytes, 20, "XYZ ");
  bytes.at(36) = 'a';
  bytes.at(37) = 'c';
  bytes.at(38) = 's';
  bytes.at(39) = 'p';
  writeFourcc(bytes, 48, "OCL ");
  writeFourcc(bytes, 52, "TEST");
  writeFourcc(bytes, 80, "OCL ");
  writeU32(bytes, 128, static_cast<std::uint32_t>(tags.size()));

  for (std::size_t index = 0; index < tags.size(); ++index) {
    pad4(bytes);
    const std::uint32_t tagOffset = static_cast<std::uint32_t>(bytes.size());
    bytes.insert(bytes.end(), tags[index].second.begin(), tags[index].second.end());
    const std::size_t record = 132 + index * 12;
    writeFourcc(bytes, record, tags[index].first);
    writeU32(bytes, record + 4, tagOffset);
    writeU32(bytes, record + 8, static_cast<std::uint32_t>(tags[index].second.size()));
  }
  writeU32(bytes, 0, static_cast<std::uint32_t>(bytes.size()));
  return bytes;
}

std::vector<std::uint8_t> minimalIcc() {
  return iccWithTags({ { "desc", descTag("Tiny RGB") } });
}

std::vector<std::uint8_t> rgbMatrixIccWithTrc(
  const std::vector<std::uint8_t>& trc,
  std::string_view description
) {
  return iccWithTags({
    { "desc", descTag(description) },
    { "cprt", textTag("OCL test fixture") },
    { "wtpt", xyzTag(0x0000f6d6, 0x00010000, 0x0000d32d) },
    { "rXYZ", xyzTag(0x00006fa2, 0x000038f5, 0x00000390) },
    { "gXYZ", xyzTag(0x00006299, 0x0000b785, 0x000018da) },
    { "bXYZ", xyzTag(0x000024a0, 0x00000f84, 0x0000b6cf) },
    { "rTRC", trc },
    { "gTRC", trc },
    { "bTRC", trc }
  });
}

std::vector<std::uint8_t> rgbMatrixIcc() {
  const std::vector<std::uint8_t> gamma = gammaTag(2.2);
  return rgbMatrixIccWithTrc(gamma, "Matrix RGB");
}

std::vector<std::uint8_t> identityCurve8() {
  std::vector<std::uint8_t> values;
  values.reserve(256);
  for (std::uint16_t value = 0; value < 256; ++value) {
    values.push_back(static_cast<std::uint8_t>(value));
  }
  return values;
}

std::vector<std::uint8_t> identityCurve16() {
  std::vector<std::uint8_t> values;
  values.reserve(512);
  for (std::uint32_t index = 0; index < 256; ++index) {
    appendU16(values, static_cast<std::uint16_t>(std::round(static_cast<double>(index) * 65535.0 / 255.0)));
  }
  return values;
}

std::vector<std::uint8_t> xyzOutputCurve8() {
  std::vector<std::uint8_t> values;
  values.reserve(256);
  for (std::uint16_t value = 0; value < 256; ++value) {
    values.push_back(static_cast<std::uint8_t>(std::round(static_cast<double>(value) * 128.0 / 255.0)));
  }
  return values;
}

std::vector<std::uint8_t> xyzOutputCurve16() {
  std::vector<std::uint8_t> values;
  values.reserve(512);
  for (std::uint32_t index = 0; index < 256; ++index) {
    appendU16(values, static_cast<std::uint16_t>(std::round(static_cast<double>(index) * 32768.0 / 255.0)));
  }
  return values;
}

void appendIdentityMatrix(std::vector<std::uint8_t>& bytes) {
  const std::array<std::int32_t, 9> matrix{
    0x00010000, 0, 0,
    0, 0x00010000, 0,
    0, 0, 0x00010000
  };
  for (std::int32_t value : matrix) {
    appendI32(bytes, value);
  }
}

std::vector<std::uint8_t> identityMft1A2BTag(std::uint8_t gridPoints = 3) {
  std::vector<std::uint8_t> bytes;
  appendFourcc(bytes, "mft1");
  appendU32(bytes, 0);
  bytes.push_back(3);
  bytes.push_back(3);
  bytes.push_back(gridPoints);
  bytes.push_back(0);
  appendIdentityMatrix(bytes);

  const std::vector<std::uint8_t> input = identityCurve8();
  for (std::size_t channel = 0; channel < 3; ++channel) {
    bytes.insert(bytes.end(), input.begin(), input.end());
  }
  for (std::uint8_t red = 0; red < gridPoints; ++red) {
    for (std::uint8_t green = 0; green < gridPoints; ++green) {
      for (std::uint8_t blue = 0; blue < gridPoints; ++blue) {
        bytes.push_back(static_cast<std::uint8_t>(std::round(static_cast<double>(red) * 255.0 / (gridPoints - 1))));
        bytes.push_back(static_cast<std::uint8_t>(std::round(static_cast<double>(green) * 255.0 / (gridPoints - 1))));
        bytes.push_back(static_cast<std::uint8_t>(std::round(static_cast<double>(blue) * 255.0 / (gridPoints - 1))));
      }
    }
  }
  const std::vector<std::uint8_t> output = xyzOutputCurve8();
  for (std::size_t channel = 0; channel < 3; ++channel) {
    bytes.insert(bytes.end(), output.begin(), output.end());
  }
  pad4(bytes);
  return bytes;
}

std::vector<std::uint8_t> identityMft2A2BTag(std::uint8_t gridPoints = 3) {
  std::vector<std::uint8_t> bytes;
  appendFourcc(bytes, "mft2");
  appendU32(bytes, 0);
  bytes.push_back(3);
  bytes.push_back(3);
  bytes.push_back(gridPoints);
  bytes.push_back(0);
  appendIdentityMatrix(bytes);
  appendU16(bytes, 256);
  appendU16(bytes, 256);

  const std::vector<std::uint8_t> input = identityCurve16();
  for (std::size_t channel = 0; channel < 3; ++channel) {
    bytes.insert(bytes.end(), input.begin(), input.end());
  }
  for (std::uint8_t red = 0; red < gridPoints; ++red) {
    for (std::uint8_t green = 0; green < gridPoints; ++green) {
      for (std::uint8_t blue = 0; blue < gridPoints; ++blue) {
        appendU16(bytes, static_cast<std::uint16_t>(std::round(static_cast<double>(red) * 65535.0 / (gridPoints - 1))));
        appendU16(bytes, static_cast<std::uint16_t>(std::round(static_cast<double>(green) * 65535.0 / (gridPoints - 1))));
        appendU16(bytes, static_cast<std::uint16_t>(std::round(static_cast<double>(blue) * 65535.0 / (gridPoints - 1))));
      }
    }
  }
  const std::vector<std::uint8_t> output = xyzOutputCurve16();
  for (std::size_t channel = 0; channel < 3; ++channel) {
    bytes.insert(bytes.end(), output.begin(), output.end());
  }
  pad4(bytes);
  return bytes;
}

std::int32_t s15Fixed16(double value) {
  return static_cast<std::int32_t>(std::round(value * 65536.0));
}

std::uint16_t xyzCarrierU1Fixed15(double value) {
  return static_cast<std::uint16_t>(std::round(value * 32768.0));
}

void appendMabHeader(
  std::vector<std::uint8_t>& bytes,
  std::size_t& bCurveOffsetField,
  std::size_t& matrixOffsetField,
  std::size_t& mCurveOffsetField,
  std::size_t& clutOffsetField,
  std::size_t& aCurveOffsetField
) {
  appendFourcc(bytes, "mAB ");
  appendU32(bytes, 0);
  bytes.push_back(3);
  bytes.push_back(3);
  appendU16(bytes, 0);
  bCurveOffsetField = bytes.size();
  appendU32(bytes, 0);
  matrixOffsetField = bytes.size();
  appendU32(bytes, 0);
  mCurveOffsetField = bytes.size();
  appendU32(bytes, 0);
  clutOffsetField = bytes.size();
  appendU32(bytes, 0);
  aCurveOffsetField = bytes.size();
  appendU32(bytes, 0);
}

void appendThreeCurves(std::vector<std::uint8_t>& bytes, const std::vector<std::uint8_t>& curve) {
  for (std::size_t channel = 0; channel < 3; ++channel) {
    bytes.insert(bytes.end(), curve.begin(), curve.end());
  }
}

void appendIdentityMabClut(std::vector<std::uint8_t>& bytes, std::uint8_t gridPoints = 2) {
  for (std::size_t channel = 0; channel < 16; ++channel) {
    bytes.push_back(channel < 3 ? gridPoints : 0);
  }
  bytes.push_back(2);
  bytes.push_back(0);
  bytes.push_back(0);
  bytes.push_back(0);
  const double divisor = static_cast<double>(gridPoints - 1);
  for (std::uint32_t red = 0; red < gridPoints; ++red) {
    for (std::uint32_t green = 0; green < gridPoints; ++green) {
      for (std::uint32_t blue = 0; blue < gridPoints; ++blue) {
        appendU16(bytes, xyzCarrierU1Fixed15(static_cast<double>(red) / divisor));
        appendU16(bytes, xyzCarrierU1Fixed15(static_cast<double>(green) / divisor));
        appendU16(bytes, xyzCarrierU1Fixed15(static_cast<double>(blue) / divisor));
      }
    }
  }
  pad4(bytes);
}

void appendMabAffineMatrix(
  std::vector<std::uint8_t>& bytes,
  std::array<double, 9> matrix,
  std::array<double, 3> offsets
) {
  for (double value : matrix) {
    appendI32(bytes, s15Fixed16(value));
  }
  for (double value : offsets) {
    appendI32(bytes, s15Fixed16(value));
  }
}

std::vector<std::uint8_t> mabBOnlyA2BTag() {
  std::vector<std::uint8_t> bytes;
  std::size_t bField = 0;
  std::size_t matrixField = 0;
  std::size_t mField = 0;
  std::size_t clutField = 0;
  std::size_t aField = 0;
  appendMabHeader(bytes, bField, matrixField, mField, clutField, aField);
  writeU32(bytes, bField, static_cast<std::uint32_t>(bytes.size()));
  appendThreeCurves(bytes, gammaTag(2.0));
  return bytes;
}

std::vector<std::uint8_t> mabFullA2BTag() {
  std::vector<std::uint8_t> bytes;
  std::size_t bField = 0;
  std::size_t matrixField = 0;
  std::size_t mField = 0;
  std::size_t clutField = 0;
  std::size_t aField = 0;
  appendMabHeader(bytes, bField, matrixField, mField, clutField, aField);

  writeU32(bytes, aField, static_cast<std::uint32_t>(bytes.size()));
  appendThreeCurves(bytes, gammaTag(1.0));

  writeU32(bytes, clutField, static_cast<std::uint32_t>(bytes.size()));
  appendIdentityMabClut(bytes);

  writeU32(bytes, mField, static_cast<std::uint32_t>(bytes.size()));
  appendThreeCurves(bytes, gammaTag(2.0));

  writeU32(bytes, matrixField, static_cast<std::uint32_t>(bytes.size()));
  appendMabAffineMatrix(
    bytes,
    {
      0.5, 0.0, 0.0,
      0.0, 0.25, 0.0,
      0.0, 0.0, 0.75
    },
    { 0.125, 0.0625, 0.0 }
  );

  writeU32(bytes, bField, static_cast<std::uint32_t>(bytes.size()));
  appendThreeCurves(bytes, gammaTag(1.0));
  return bytes;
}

std::vector<std::uint8_t> rgbA2BIcc(std::vector<std::uint8_t> a2b0) {
  std::vector<std::uint8_t> bytes = iccWithTags({
    { "desc", descTag("A2B RGB") },
    { "cprt", textTag("OCL test fixture") },
    { "wtpt", xyzTag(0x0000f6d6, 0x00010000, 0x0000d32d) },
    { "chad", identityChadTag() },
    { "A2B0", std::move(a2b0) }
  });
  writeFourcc(bytes, 12, "scnr");
  return bytes;
}

std::size_t tagRecordOffset(const std::vector<std::uint8_t>& bytes, std::string_view signature) {
  const std::uint32_t tagCount =
    (static_cast<std::uint32_t>(bytes.at(128)) << 24) |
    (static_cast<std::uint32_t>(bytes.at(129)) << 16) |
    (static_cast<std::uint32_t>(bytes.at(130)) << 8) |
    static_cast<std::uint32_t>(bytes.at(131));
  for (std::uint32_t index = 0; index < tagCount; ++index) {
    const std::size_t record = 132 + static_cast<std::size_t>(index) * 12;
    if (std::string_view(reinterpret_cast<const char*>(bytes.data() + record), 4) == signature) {
      return record;
    }
  }
  throw std::runtime_error("test ICC tag was not found");
}

std::size_t tagPayloadOffset(const std::vector<std::uint8_t>& bytes, std::string_view signature) {
  const std::size_t record = tagRecordOffset(bytes, signature);
  return (static_cast<std::uint32_t>(bytes.at(record + 4)) << 24) |
    (static_cast<std::uint32_t>(bytes.at(record + 5)) << 16) |
    (static_cast<std::uint32_t>(bytes.at(record + 6)) << 8) |
    static_cast<std::uint32_t>(bytes.at(record + 7));
}

std::size_t tagPayloadSize(const std::vector<std::uint8_t>& bytes, std::string_view signature) {
  const std::size_t record = tagRecordOffset(bytes, signature);
  return (static_cast<std::uint32_t>(bytes.at(record + 8)) << 24) |
    (static_cast<std::uint32_t>(bytes.at(record + 9)) << 16) |
    (static_cast<std::uint32_t>(bytes.at(record + 10)) << 8) |
    static_cast<std::uint32_t>(bytes.at(record + 11));
}

void writeIdentityChad(std::vector<std::uint8_t>& bytes) {
  const std::size_t chad = tagPayloadOffset(bytes, "chad");
  writeFourcc(bytes, chad, "sf32");
  writeU32(bytes, chad + 4, 0);
  const std::array<std::int32_t, 9> identity{
    0x00010000, 0, 0,
    0, 0x00010000, 0,
    0, 0, 0x00010000
  };
  for (std::size_t index = 0; index < identity.size(); ++index) {
    writeI32(bytes, chad + 8 + index * 4, identity[index]);
  }
}

void validatesConformantBytes() {
  const std::vector<std::uint8_t> bytes = rgbMatrixIcc();
  const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
  expect(validated.status == ocl::coloragent::ProfileValidationStatus::valid, "conformant ICC should validate");
  expect(validated.normalizedBytes == bytes, "valid ICC bytes should be unchanged");
  expect(
    validated.identity == ocl::digest::blake3PrefixedBase58b12("icc", bytes),
    "ICC identity should hash validated bytes"
  );
}

void repairsTrailingBytes() {
  std::vector<std::uint8_t> bytes = rgbMatrixIcc();
  const std::vector<std::uint8_t> normalizedBytes = bytes;
  bytes.push_back(0xab);
  bytes.push_back(0xcd);
  const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
  expect(validated.status == ocl::coloragent::ProfileValidationStatus::normalized, "trailing bytes should be normalized");
  expect(validated.normalizedBytes == normalizedBytes, "trailing-byte repair should preserve declared payload");
  expect(
    validated.identity == ocl::digest::blake3PrefixedBase58b12("icc", normalizedBytes),
    "normalized ICC identity should hash normalized bytes"
  );
}

void rejectsMalformedBytes() {
  std::vector<std::uint8_t> bytes = minimalIcc();
  bytes.at(36) = 'x';
  const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
  expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "missing acsp should reject");
  expect(validated.identity.empty(), "invalid ICC should not receive identity");
}

void rejectsInvalidTagExtent() {
  std::vector<std::uint8_t> bytes = minimalIcc();
  writeU32(bytes, 136, 120);
  const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
  expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "invalid tag extent should reject");
  expect(validated.identity.empty(), "invalid tag extent should not receive identity");
}

void rejectsInvalidHeaderFacts() {
  {
    std::vector<std::uint8_t> bytes = minimalIcc();
    writeU32(bytes, 8, 0x01000000);
    const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
    expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "unsupported ICC major version should reject");
  }
  {
    std::vector<std::uint8_t> bytes = minimalIcc();
    writeFourcc(bytes, 12, "bad!");
    const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
    expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "invalid ICC profile class should reject");
  }
  {
    std::vector<std::uint8_t> bytes = minimalIcc();
    bytes.at(100) = 1;
    const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
    expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "non-zero ICC reserved header bytes should reject");
  }
}

void rejectsInvalidTagTableShape() {
  {
    std::vector<std::uint8_t> bytes = iccWithTags({
      { "desc", descTag("First") },
      { "desc", descTag("Second") }
    });
    const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
    expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "duplicate ICC tag signatures should reject");
  }
  {
    std::vector<std::uint8_t> bytes = minimalIcc();
    writeU32(bytes, 136, 133);
    const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
    expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "misaligned ICC tag offsets should reject");
  }
}

void rejectsFuzzedValidationEdges() {
  {
    std::vector<std::uint8_t> bytes = rgbMatrixIcc();
    bytes.push_back(0);
    ocl::coloragent::ProfileValidationPolicy policy;
    policy.repairTrailingBytes = false;
    const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes, policy);
    expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "trailing bytes should reject when repair is disabled");
    expect(validated.diagnostics.front().code == ocl::coloragent::DiagnosticCode::invalidDeclaredSize,
      "disabled trailing-byte repair should report invalid declared size");
  }
  {
    const std::vector<std::uint8_t> bytes = rgbMatrixIcc();
    ocl::coloragent::ProfileValidationPolicy policy;
    policy.maxBytes = bytes.size() - 1;
    const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes, policy);
    expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "payload exceeding policy max should reject");
    expect(validated.diagnostics.front().code == ocl::coloragent::DiagnosticCode::payloadTooLarge,
      "payload exceeding policy max should report payloadTooLarge");
  }
  {
    std::vector<std::uint8_t> bytes = rgbMatrixIcc();
    ocl::coloragent::ProfileValidationPolicy policy;
    policy.maxTagCount = 1;
    const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes, policy);
    expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "tag count above policy max should reject");
    expect(validated.diagnostics.front().code == ocl::coloragent::DiagnosticCode::tooManyTags,
      "tag count above policy max should report tooManyTags");
  }
  {
    std::vector<std::uint8_t> bytes = minimalIcc();
    writeU32(bytes, 128, 100);
    const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
    expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "tag table extending past payload should reject");
    expect(validated.diagnostics.front().code == ocl::coloragent::DiagnosticCode::tagTableOutOfBounds,
      "tag table extending past payload should report tagTableOutOfBounds");
  }
  {
    std::vector<std::uint8_t> bytes = rgbMatrixIcc();
    const std::size_t redCurveOffset = tagPayloadOffset(bytes, "rTRC");
    const std::size_t greenCurveRecord = tagRecordOffset(bytes, "gTRC");
    const std::size_t blueCurveRecord = tagRecordOffset(bytes, "bTRC");
    writeU32(bytes, greenCurveRecord + 4, static_cast<std::uint32_t>(redCurveOffset));
    writeU32(bytes, blueCurveRecord + 4, static_cast<std::uint32_t>(redCurveOffset));
    const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
    expect(validated.valid(), "shared identical ICC tag payload extents should be validated");
  }
  {
    std::vector<std::uint8_t> bytes = rgbMatrixIcc();
    const std::size_t redOffset = tagPayloadOffset(bytes, "rXYZ");
    const std::size_t greenRecord = tagRecordOffset(bytes, "gXYZ");
    writeU32(bytes, greenRecord + 4, static_cast<std::uint32_t>(redOffset + 4));
    const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
    expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "overlapping ICC tag payloads should reject");
    expect(validated.diagnostics.front().code == ocl::coloragent::DiagnosticCode::tagOverlap,
      "overlapping ICC tag payloads should report tagOverlap");
  }
  {
    std::vector<std::uint8_t> bytes = rgbMatrixIcc();
    writeU32(bytes, tagPayloadOffset(bytes, "desc") + 8, 100000);
    const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
    expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "malformed desc text tag should reject");
    expect(validated.diagnostics.front().code == ocl::coloragent::DiagnosticCode::invalidRequiredTag,
      "malformed desc text tag should report invalidRequiredTag");
  }
  {
    std::vector<std::uint8_t> bytes = rgbMatrixIcc();
    writeU32(bytes, tagRecordOffset(bytes, "rXYZ") + 8, 12);
    const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
    expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "malformed required XYZ tag should reject");
    expect(validated.diagnostics.front().code == ocl::coloragent::DiagnosticCode::invalidRequiredTag,
      "malformed required XYZ tag should report invalidRequiredTag");
  }
  {
    std::vector<std::uint8_t> bytes = rgbMatrixIcc();
    writeU32(bytes, tagPayloadOffset(bytes, "rTRC") + 8, 4096);
    const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
    expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "hostile required TRC table dimensions should reject");
    expect(validated.diagnostics.front().code == ocl::coloragent::DiagnosticCode::invalidRequiredTag,
      "hostile required TRC table dimensions should report invalidRequiredTag");
  }
}

void rejectsMissingRequiredTags() {
  const std::vector<std::uint8_t> bytes = minimalIcc();
  const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
  expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "incomplete RGB matrix ICC should reject");
  expect(validated.identity.empty(), "incomplete RGB matrix ICC should not receive identity");
  expect(!validated.diagnostics.empty(), "incomplete RGB matrix ICC should report diagnostics");
  expect(
    validated.diagnostics.front().code == ocl::coloragent::DiagnosticCode::missingRequiredTag,
    "incomplete RGB matrix ICC should report a missing required tag"
  );
}

void rejectsMissingCopyrightTag() {
  const std::vector<std::uint8_t> gamma = gammaTag(2.2);
  const std::vector<std::uint8_t> bytes = iccWithTags({
    { "desc", descTag("Matrix RGB without copyright") },
    { "wtpt", xyzTag(0x0000f6d6, 0x00010000, 0x0000d32d) },
    { "rXYZ", xyzTag(0x00006fa2, 0x000038f5, 0x00000390) },
    { "gXYZ", xyzTag(0x00006299, 0x0000b785, 0x000018da) },
    { "bXYZ", xyzTag(0x000024a0, 0x00000f84, 0x0000b6cf) },
    { "rTRC", gamma },
    { "gTRC", gamma },
    { "bTRC", gamma }
  });
  const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
  expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "ICC missing cprt should reject");
  expect(validated.identity.empty(), "ICC missing cprt should not receive identity");
  expect(!validated.diagnostics.empty(), "ICC missing cprt should report diagnostics");
  expect(validated.diagnostics.front().code == ocl::coloragent::DiagnosticCode::missingRequiredTag, "ICC missing cprt should report missing required tag");
  expect(validated.diagnostics.front().message.find("cprt") != std::string::npos, "ICC missing cprt diagnostic should name cprt");
}

void rejectsInvalidCopyrightTag() {
  std::vector<std::uint8_t> bytes = rgbMatrixIcc();
  writeFourcc(bytes, tagPayloadOffset(bytes, "cprt"), "desc");
  const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
  expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "ICC with wrong cprt tag type should reject");
  expect(validated.identity.empty(), "ICC with wrong cprt tag type should not receive identity");
  expect(!validated.diagnostics.empty(), "ICC with wrong cprt tag type should report diagnostics");
  expect(validated.diagnostics.front().code == ocl::coloragent::DiagnosticCode::invalidRequiredTag, "ICC with wrong cprt tag type should report invalid required tag");
  expect(validated.diagnostics.front().message.find("cprt") != std::string::npos, "invalid cprt diagnostic should name cprt");
}

void unsupportedProfilesMustPassCommonRequiredTags() {
  {
    std::vector<std::uint8_t> bytes = iccWithTags({ { "desc", descTag("Bare CMYK") } });
    writeFourcc(bytes, 16, "CMYK");
    const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
    expect(validated.status == ocl::coloragent::ProfileValidationStatus::invalid, "unsupported ICC missing common required tags should reject");
    expect(validated.identity.empty(), "unsupported malformed ICC should not receive identity");
    expect(!validated.diagnostics.empty(), "unsupported malformed ICC should report diagnostics");
    expect(validated.diagnostics.front().code == ocl::coloragent::DiagnosticCode::missingRequiredTag, "unsupported malformed ICC should fail structural validation");
  }
  {
    std::vector<std::uint8_t> bytes = iccWithTags({
      { "desc", descTag("Structurally valid CMYK") },
      { "cprt", textTag("OCL test fixture") },
      { "wtpt", xyzTag(0x0000f6d6, 0x00010000, 0x0000d32d) }
    });
    writeFourcc(bytes, 16, "CMYK");
    const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
    expect(validated.status == ocl::coloragent::ProfileValidationStatus::unsupportedProfileModel, "structurally valid CMYK ICC should be validated as unsupported");
    expect(validated.normalizedBytes == bytes, "unsupported CMYK ICC should preserve validated bytes");
    expect(!validated.identity.empty(), "unsupported CMYK ICC should receive identity");
  }
}

void characterizesValidatedIccIndependentlyOfRecognitionAndExecution() {
  expect(
    ocl::coloragent::transferEncodingForNamedProfile(
      ocl::coloragent::NamedProfileId::parse(ocl::coloragent::kSrgbProfile)
    ) == ocl::coloragent::TransferEncoding::profileEncoded,
    "display sRGB should use profile-encoded transfer semantics"
  );
  expect(
    ocl::coloragent::transferEncodingForNamedProfile(
      ocl::coloragent::NamedProfileId::parse(ocl::coloragent::kSrgbLinearProfile)
    ) == ocl::coloragent::TransferEncoding::linear,
    "linear sRGB should use linear transfer semantics"
  );
  const std::vector<std::uint8_t> srgb = ocl::coloragent::srgbProfileIcc();
  const ocl::coloragent::IccColorSpace named =
    ocl::coloragent::characterizeIccProfile(srgb);
  expect(named.profile.identity.str() == ocl::coloragent::iccIdentityForBytes(srgb),
    "ICC ColorSpace should retain canonical profile identity");
  expect(named.namedEquivalent && named.namedEquivalent->str() == ocl::coloragent::kSrgbProfile,
    "recognized ICC ColorSpace should retain optional named equivalence");
  const auto recognizedIdentity =
    ocl::coloragent::namedProfileForCanonicalIccIdentity(named.profile.identity);
  expect(recognizedIdentity && recognizedIdentity->str() == ocl::coloragent::kSrgbProfile,
    "canonical ICC identity recognition should remain owned by ColorAgent");

  const std::vector<std::uint8_t> unrecognizedRgb = rgbMatrixIcc();
  const ocl::coloragent::IccColorSpace exact =
    ocl::coloragent::characterizeIccProfile(unrecognizedRgb);
  expect(exact.profile.dataColourSpace == ocl::coloragent::IccDataColourSpace::rgb,
    "unrecognized RGB ICC should retain typed RGB data colour space");
  expect(!exact.namedEquivalent.has_value(),
    "valid unrecognized RGB ICC should not acquire an unknown named sentinel");
  expect(!ocl::coloragent::namedProfileForCanonicalIccIdentity(exact.profile.identity),
    "unrecognized canonical ICC identity should remain unnamed");

  const std::vector<std::uint8_t> swop = ocl::coloragent::usWebCoatedSwopProfileIcc();
  const ocl::coloragent::IccColorSpace cmyk =
    ocl::coloragent::characterizeIccProfile(swop);
  expect(cmyk.profile.dataColourSpace == ocl::coloragent::IccDataColourSpace::cmyk,
    "valid CMYK ICC should remain characterizable independently of operation support");
  expect(cmyk.profile.pcs == ocl::coloragent::ProfileConnectionSpace::lab,
    "valid CMYK ICC should retain its typed Lab PCS");
  expect(cmyk.profile.channelCount == 4,
    "valid CMYK ICC ColorSpace should retain four-channel cardinality");

  const std::array<std::pair<std::string_view, ocl::coloragent::IccDataColourSpace>, 3> models{{
    { "Lab ", ocl::coloragent::IccDataColourSpace::lab },
    { "XYZ ", ocl::coloragent::IccDataColourSpace::xyz },
    { "GRAY", ocl::coloragent::IccDataColourSpace::gray }
  }};
  for (const auto& [signature, expectedModel] : models) {
    std::vector<std::pair<std::string, std::vector<std::uint8_t>>> tags{
      { "desc", descTag("Typed non-RGB profile") },
      { "cprt", textTag("OCL test fixture") },
      { "wtpt", xyzTag(0x0000f6d6, 0x00010000, 0x0000d32d) }
    };
    if (signature == "GRAY") tags.emplace_back("kTRC", gammaTag(2.2));
    std::vector<std::uint8_t> profile = iccWithTags(std::move(tags));
    writeFourcc(profile, 16, signature);
    if (signature == "Lab ") writeFourcc(profile, 20, "Lab ");
    const ocl::coloragent::IccColorSpace characterized =
      ocl::coloragent::characterizeIccProfile(profile);
    expect(characterized.profile.dataColourSpace == expectedModel,
      "valid non-RGB ICC should retain its typed data colour space");
  }

  expectThrows([] {
    (void)ocl::coloragent::ColorProfileId::parse("icc-not-base58b12");
  }, "ICC identity type should reject malformed compact identities");
  expectThrows([] {
    const std::array<std::uint8_t, 4> invalid{ 0, 1, 2, 3 };
    (void)ocl::coloragent::characterizeIccProfile(invalid);
  }, "malformed ICC should fail ColorSpace instead of producing a corrupt variant");
}

void validatesIcc2ProfilesAsUnsupportedProfileModel() {
  std::vector<std::uint8_t> bytes = rgbMatrixIcc();
  writeU32(bytes, 8, 0x05000000);
  const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
  expect(validated.status == ocl::coloragent::ProfileValidationStatus::unsupportedProfileModel, "ICC.2/v5 profile should be validated but unsupported");
  expect(validated.normalizedBytes == bytes, "unsupported ICC.2/v5 material should preserve validated bytes");
  expect(!validated.identity.empty(), "unsupported ICC.2/v5 material should still receive identity");
}

void parsesHeaderAndTextTags() {
  const std::vector<std::uint8_t> bytes = rgbMatrixIcc();
  const ocl::coloragent::ParseResult parsed = ocl::coloragent::parseProfile(bytes);
  expect(parsed.parsed(), "valid ICC should parse");
  expect(parsed.profileClass == "mntr", "profile class should be parsed");
  expect(parsed.colorSpace == "RGB ", "data color space should be parsed");
  expect(parsed.pcs == "XYZ ", "PCS should be parsed");
  expect(parsed.tags.size() == 9, "tag table should be parsed");

  const ocl::coloragent::ProfileInspection inspection = ocl::coloragent::inspectParsedProfile(parsed);
  expect(inspection.description && *inspection.description == "Matrix RGB", "desc text should be inspected");
  expect(inspection.isRgb, "RGB color space should be classified");
}

void inspectsRgbMatrixAndSharedToneCurves() {
  const std::vector<std::uint8_t> bytes = rgbMatrixIcc();
  const ocl::coloragent::ProfileInspection inspection = ocl::coloragent::inspectProfile(bytes);
  expect(inspection.identity == ocl::digest::blake3PrefixedBase58b12("icc", bytes), "inspection should carry identity");
  expect(inspection.description && *inspection.description == "Matrix RGB", "inspection should read desc");
  expect(inspection.copyright && *inspection.copyright == "OCL test fixture", "inspection should read cprt text");
  expect(inspection.createdAt[0] == 0 && inspection.createdAt[1] == 0 && inspection.createdAt[2] == 0,
    "inspection should expose ICC header creation date fields");
  expect(inspection.hasMatrixRgb, "RGB matrix colorants should be reported");
  expect(inspection.mediaWhitePoint.has_value(), "media white point should be reported");
  expect(inspection.redToneCurve.has_value(), "red TRC should be reported");
  expect(inspection.hasSharedRgbTrc, "identical channel TRCs should be reported as shared");
  expect(inspection.redToneCurve->kind == ocl::coloragent::ToneCurveKind::gamma, "single-entry curv should report gamma");
}

void verifiesDistributedProfileManifest() {
  const std::string profileDir = OCL_COLORAGENT_PROFILE_DIR;
  expect(!profileDir.empty(), "profile directory should be provided by CMake");

  const ocl::coloragent::ProfileRegistry registry = ocl::coloragent::loadProfileRegistry(profileDir);
  const std::array<BuiltInProfileFixture, 12> fixtures = builtInProfileFixtures();

  expect(registry.profiles.size() == fixtures.size(), "profile registry should load all manifest entries");
  for (const BuiltInProfileFixture& fixture : fixtures) {
    const auto it = std::find_if(
      registry.profiles.begin(),
      registry.profiles.end(),
      [&](const ocl::coloragent::ProfileManifestEntry& entry) {
        return entry.token == fixture.token;
      }
    );
    expect(it != registry.profiles.end(), "profile registry should expose built-in token");
    expect(it->filename == fixture.filename, "profile registry filename should match manifest");
    expect(it->iccIdentity == fixture.identity, "profile registry identity should match manifest");
    expect(it->sha256 == fixture.sha256, "profile registry sha256 should match manifest");
    expect(it->byteLength == fixture.byteLength, "profile registry length should match manifest");
    expect(!it->canonicalStandardName.empty(), "profile registry should expose canonical standard name");
    expect(!it->colorSpace.empty(), "profile registry should expose color-space provenance");
    expect(it->origin.rfind("Generated by OCL", 0) == 0, "profile registry should expose OCL generation origin");
    expect(it->redistributionLicense == "OCL project profile payload", "profile registry should expose redistribution license");
    expect(!it->expectedGamut.empty(), "profile registry should expose expected gamut");
    expect(!it->expectedTransfer.empty(), "profile registry should expose expected transfer");
    expect(it->expectedWhite == "d50-pcs", "profile registry should expose expected white");
    expect(it->requiresChromaticAdaptation, "profile registry should require chromatic adaptation evidence");
    expect(it->normalizedBytes.size() == fixture.byteLength, "profile registry should carry validated bytes");
    expect(it->inspection.profileClass == "mntr", "built-in ICC profile class should be monitor");
    expect(it->inspection.colorSpace == "RGB ", "built-in ICC color space should be RGB");
    expect(it->inspection.pcs == "XYZ ", "built-in ICC PCS should be XYZ");
    expect(it->inspection.hasMatrixRgb, "built-in ICC should inspect as RGB matrix");
    expect(it->inspection.hasSharedRgbTrc, "built-in ICC should inspect shared RGB TRC");
    expect(it->inspection.description && *it->inspection.description == fixture.description, "built-in ICC description should match");
    const auto* byName = ocl::coloragent::findProfile(
      registry,
      ocl::coloragent::NamedProfileId::parse(fixture.token)
    );
    expect(byName == &*it, "profile registry should resolve the complete profile by typed name");
    const auto* byIdentity = ocl::coloragent::findProfile(
      registry,
      ocl::coloragent::ColorProfileId::parse(fixture.identity)
    );
    expect(byIdentity == &*it, "profile registry should resolve the complete profile by exact ICC identity");
  }
  const auto* byNclx = ocl::coloragent::findProfile(
    registry,
    ocl::coloragent::kSrgbProfileNclx
  );
  expect(byNclx && byNclx->token == ocl::coloragent::kSrgbProfile,
    "profile registry should resolve the complete sRGB profile by NCLX");
}

void generatedProfilesMatchDistributedPayloads() {
  const std::string profileDir = OCL_COLORAGENT_PROFILE_DIR;
  const std::array<std::pair<std::string_view, std::vector<std::uint8_t>>, 12> generated{ {
    { "srgb.icc", ocl::coloragent::srgbProfileIcc() },
    { "srgb@linear.icc", ocl::coloragent::srgbLinearProfileIcc() },
    { "rec2020@linear.icc", ocl::coloragent::rec2020LinearProfileIcc() },
    { "adobe-rgb.icc", ocl::coloragent::adobeRgbProfileIcc() },
    { "adobe-rgb@linear.icc", ocl::coloragent::adobeRgbLinearProfileIcc() },
    { "display-p3.icc", ocl::coloragent::displayP3ProfileIcc() },
    { "display-p3@linear.icc", ocl::coloragent::displayP3LinearProfileIcc() },
    { "dci-p3.icc", ocl::coloragent::dciP3ProfileIcc() },
    { "dci-p3@linear.icc", ocl::coloragent::dciP3LinearProfileIcc() },
    { "aces2065-1@linear.icc", ocl::coloragent::aces2065LinearProfileIcc() },
    { "aces-ap1@linear.icc", ocl::coloragent::acesAp1LinearProfileIcc() },
    { "romm@linear.icc", ocl::coloragent::rommLinearProfileIcc() }
  } };
  for (const auto& [filename, bytes] : generated) {
    const std::vector<std::uint8_t> distributed = readBinaryFile(profileDir + "/" + std::string(filename));
    expect(bytes == distributed, "ICC-owned generated profile bytes should match distributed payload");
    const ocl::coloragent::ProfileValidationResult validated = ocl::coloragent::validateAndNormalizeProfile(bytes);
    expect(validated.status == ocl::coloragent::ProfileValidationStatus::valid, "ICC-owned generated profile should re-validate");
    expect(validated.identity == ocl::coloragent::iccIdentityForBytes(bytes), "ICC-owned identity helper should match validation identity");
  }
}

void rejectsDistributedProfileManifestDrift() {
  {
    const std::filesystem::path profileDir = copyProfileDirectory("sha");
    try {
      std::string manifest = readTextFile(profileDir / "manifest.json");
      replaceFirst(
        manifest,
        "6139867fc98f8d0b60d3f2efa38e09ebf789c3a2fba1a0530f5a185911a3b3b9",
        "0139867fc98f8d0b60d3f2efa38e09ebf789c3a2fba1a0530f5a185911a3b3b9"
      );
      writeTextFile(profileDir / "manifest.json", manifest);
      expectThrows(
        [&] { (void)ocl::coloragent::loadProfileRegistry(profileDir); },
        "profile registry should reject SHA-256 drift"
      );
    } catch (...) {
      std::filesystem::remove_all(profileDir);
      throw;
    }
    std::filesystem::remove_all(profileDir);
  }

  {
    const std::filesystem::path profileDir = copyProfileDirectory("expected-transfer");
    try {
      std::string manifest = readTextFile(profileDir / "manifest.json");
      replaceFirst(
        manifest,
        "\"expected_transfer\": \"srgb\"",
        "\"expected_transfer\": \"linear\""
      );
      writeTextFile(profileDir / "manifest.json", manifest);
      expectThrows(
        [&] { (void)ocl::coloragent::loadProfileRegistry(profileDir); },
        "profile registry should reject structured transfer drift"
      );
    } catch (...) {
      std::filesystem::remove_all(profileDir);
      throw;
    }
    std::filesystem::remove_all(profileDir);
  }
}

void manifestFilenameDoesNotDriveRecognition() {
  const std::filesystem::path profileDir = copyProfileDirectory("misleading-filename");
  try {
    std::filesystem::rename(profileDir / "srgb.icc", profileDir / "misleading-adobe-rgb.icc");
    std::string manifest = readTextFile(profileDir / "manifest.json");
    replaceFirst(manifest, "\"filename\": \"srgb.icc\"", "\"filename\": \"misleading-adobe-rgb.icc\"");
    writeTextFile(profileDir / "manifest.json", manifest);

    const ocl::coloragent::ProfileRegistry registry = ocl::coloragent::loadProfileRegistry(profileDir);
    const auto it = std::find_if(
      registry.profiles.begin(),
      registry.profiles.end(),
      [](const ocl::coloragent::ProfileManifestEntry& entry) {
        return entry.token == "srgb";
      }
    );
    expect(it != registry.profiles.end(), "renamed sRGB manifest entry should still load");
    expect(it->filename == "misleading-adobe-rgb.icc", "test manifest should carry misleading filename");
    expect(it->iccIdentity == "icc-3sJzRao8ySW6TFeth", "renamed sRGB payload should retain validated identity");
    const std::optional<ocl::coloragent::NamedProfileRecognition> recognized =
      ocl::coloragent::recognizeProfile(it->inspection, &registry);
    expect(recognized.has_value(), "renamed profile should still be recognized");
    expect(recognized->token == "srgb", "recognition should use payload structure and identity, not filename");
    expect(recognized->exactManifestMatch, "renamed profile should remain an exact manifest match by identity");
  } catch (...) {
    std::filesystem::remove_all(profileDir);
    throw;
  }
  std::filesystem::remove_all(profileDir);
}

std::string externalFixtureManifestText() {
  return R"json({
  "version": 1,
  "fixtures": [
    {
      "fixture_id": "thetis:colorsync:display-p3:sample-001",
      "token": "display-p3",
      "common_profile_name": "Display P3 host profile",
      "source_system": "thetis",
      "source_path": "ColorSync:/System/Library/ColorSync/Profiles/Display P3.icc",
      "captured_at": "2026-08-25T00:00:00Z",
      "icc_identity": "icc-2xExternalFixture01",
      "sha256": "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
      "byte_length": 552,
      "profile_class": "mntr",
      "data_color_space": "RGB ",
      "pcs": "XYZ ",
      "expected_gamut": "display-p3",
      "expected_transfer": "srgb",
      "provenance": "Thetis ColorSync profile inventory fixture; bytes not distributed",
      "redistribution_license": "not distributed; recognition/provenance only",
      "distributed_payload": false
    }
  ]
})json";
}

std::filesystem::path writeExternalFixtureManifest(std::string_view label, std::string_view manifest) {
  const std::filesystem::path dir =
    std::filesystem::temp_directory_path() /
    ("ocl-icc-external-fixture-test-" + std::string(label) + "-" + std::to_string(std::rand()));
  std::filesystem::create_directories(dir);
  writeTextFile(dir / "external-fixtures.json", manifest);
  return dir / "external-fixtures.json";
}

void loadsExternalProfileFixtureManifest() {
  const std::filesystem::path manifestPath =
    writeExternalFixtureManifest("valid", externalFixtureManifestText());
  try {
    const ocl::coloragent::ExternalProfileFixtureManifest manifest =
      ocl::coloragent::loadExternalProfileFixtureManifest(manifestPath);
    expect(manifest.fixtures.size() == 1, "external fixture manifest should load one fixture");
    const ocl::coloragent::ExternalProfileFixtureEntry& fixture = manifest.fixtures.front();
    expect(fixture.fixtureId == "thetis:colorsync:display-p3:sample-001", "external fixture id should round-trip");
    expect(fixture.token == "display-p3", "external fixture token should round-trip");
    expect(fixture.commonProfileName == "Display P3 host profile", "external fixture common name should round-trip");
    expect(fixture.sourceSystem == "thetis", "external fixture source system should round-trip");
    expect(fixture.iccIdentity == "icc-2xExternalFixture01", "external fixture ICC identity should round-trip");
    expect(fixture.sha256 == "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
      "external fixture SHA-256 should round-trip");
    expect(fixture.byteLength == 552, "external fixture byte length should round-trip");
    expect(fixture.profileClass == "mntr", "external fixture profile class should round-trip");
    expect(fixture.dataColorSpace == "RGB ", "external fixture color space should round-trip");
    expect(fixture.pcs == "XYZ ", "external fixture PCS should round-trip");
    expect(fixture.expectedGamut == "display-p3", "external fixture expected gamut should round-trip");
    expect(fixture.expectedTransfer == "srgb", "external fixture expected transfer should round-trip");
    expect(!fixture.provenance.empty(), "external fixture provenance should be required");
    expect(fixture.redistributionLicense == "not distributed; recognition/provenance only",
      "external fixture license should round-trip");
    expect(!fixture.distributedPayload, "external fixture payload should not be distributed");
  } catch (...) {
    std::filesystem::remove_all(manifestPath.parent_path());
    throw;
  }
  std::filesystem::remove_all(manifestPath.parent_path());
}

void rejectsExternalProfileFixtureManifestDrift() {
  {
    std::string manifest = externalFixtureManifestText();
    replaceFirst(
      manifest,
      "\"token\": \"display-p3\"",
      "\"token\": \"aces-ap0@linear\""
    );
    replaceFirst(
      manifest,
      "\"expected_gamut\": \"display-p3\"",
      "\"expected_gamut\": \"aces-ap0\""
    );
    replaceFirst(
      manifest,
      "\"expected_transfer\": \"srgb\"",
      "\"expected_transfer\": \"linear\""
    );
    const std::filesystem::path manifestPath = writeExternalFixtureManifest("unsupported-token", manifest);
    try {
      expectThrows(
        [&] { (void)ocl::coloragent::loadExternalProfileFixtureManifest(manifestPath); },
        "external fixture manifest should reject unsupported tokens"
      );
    } catch (...) {
      std::filesystem::remove_all(manifestPath.parent_path());
      throw;
    }
    std::filesystem::remove_all(manifestPath.parent_path());
  }

  {
    std::string manifest = externalFixtureManifestText();
    replaceFirst(manifest, "\"distributed_payload\": false", "\"distributed_payload\": true");
    const std::filesystem::path manifestPath = writeExternalFixtureManifest("distributed-payload", manifest);
    try {
      expectThrows(
        [&] { (void)ocl::coloragent::loadExternalProfileFixtureManifest(manifestPath); },
        "external fixture manifest should reject distributed payload claims"
      );
    } catch (...) {
      std::filesystem::remove_all(manifestPath.parent_path());
      throw;
    }
    std::filesystem::remove_all(manifestPath.parent_path());
  }

  {
    std::string manifest = externalFixtureManifestText();
    const std::string secondFixture = R"json(,
    {
      "fixture_id": "thetis:colorsync:display-p3:sample-001",
      "token": "srgb",
      "common_profile_name": "sRGB host profile",
      "source_system": "thetis",
      "source_path": "ColorSync:/System/Library/ColorSync/Profiles/sRGB Profile.icc",
      "captured_at": "2026-08-25T00:00:00Z",
      "icc_identity": "icc-2xExternalFixture02",
      "sha256": "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789",
      "byte_length": 572,
      "profile_class": "mntr",
      "data_color_space": "RGB ",
      "pcs": "XYZ ",
      "expected_gamut": "srgb",
      "expected_transfer": "srgb",
      "provenance": "Thetis ColorSync profile inventory fixture; bytes not distributed",
      "redistribution_license": "not distributed; recognition/provenance only",
      "distributed_payload": false
    })json";
    replaceFirst(manifest, "\n  ]", secondFixture + "\n  ]");
    const std::filesystem::path manifestPath = writeExternalFixtureManifest("duplicate-fixture", manifest);
    try {
      expectThrows(
        [&] { (void)ocl::coloragent::loadExternalProfileFixtureManifest(manifestPath); },
        "external fixture manifest should reject duplicate fixture ids"
      );
    } catch (...) {
      std::filesystem::remove_all(manifestPath.parent_path());
      throw;
    }
    std::filesystem::remove_all(manifestPath.parent_path());
  }
}

void recognizesNamedProfiles() {
  const std::string profileDir = OCL_COLORAGENT_PROFILE_DIR;
  const ocl::coloragent::ProfileRegistry registry = ocl::coloragent::loadProfileRegistry(profileDir);
  for (const ocl::coloragent::ProfileManifestEntry& entry : registry.profiles) {
    const std::optional<ocl::coloragent::NamedProfileRecognition> recognized =
      ocl::coloragent::recognizeProfile(entry.inspection, &registry);
    expect(recognized.has_value(), "built-in profile should be recognized");
    expect(recognized->token == entry.token, "exact built-in recognition should return manifest token");
    expect(recognized->exactManifestMatch, "built-in recognition should report exact manifest match");
    expect(recognized->manifestIdentity == entry.iccIdentity, "built-in recognition should report manifest identity");
  }

  for (const BuiltInProfileFixture& fixture : builtInProfileFixtures()) {
    std::vector<std::uint8_t> externalBytes = readBinaryFile(profileDir + "/" + std::string(fixture.filename));
    std::string oldText(fixture.description);
    std::string newText = oldText;
    expect(newText.rfind("OCL", 0) == 0, "test fixture descriptions should be OCL-prefixed");
    newText.replace(0, 3, "Alt");
    auto it = std::search(externalBytes.begin(), externalBytes.end(), oldText.begin(), oldText.end());
    expect(it != externalBytes.end(), "test profile should contain description text");
    std::copy(newText.begin(), newText.end(), it);
    const ocl::coloragent::ProfileInspection externalInspection = ocl::coloragent::inspectProfile(externalBytes);
    const std::optional<ocl::coloragent::NamedProfileRecognition> externalRecognition =
      ocl::coloragent::recognizeProfile(externalInspection, &registry);
    expect(externalRecognition.has_value(), "structural profile should be recognized");
    expect(externalRecognition->token == std::string(fixture.token), "structural recognition should return the fixture token");
    expect(!externalRecognition->exactManifestMatch, "structural recognition should not report exact match");
    expect(externalRecognition->structuralMatch, "structural recognition should be reported");
  }

  const ocl::coloragent::ProfileInspection genericGamma = ocl::coloragent::inspectProfile(rgbMatrixIcc());
  expect(!ocl::coloragent::recognizeProfile(genericGamma, &registry), "generic gamma RGB fixture should not be named");
}

void recognitionUsesXyTolerance() {
  const std::string profileDir = OCL_COLORAGENT_PROFILE_DIR;
  const ocl::coloragent::ProfileRegistry registry = ocl::coloragent::loadProfileRegistry(profileDir);
  std::vector<std::uint8_t> bytes = readBinaryFile(profileDir + "/srgb.icc");

  const std::vector<std::uint8_t> redPattern = bytesOfHex("58595a200000000000006fa3000038f600000391");
  const auto red = std::search(bytes.begin(), bytes.end(), redPattern.begin(), redPattern.end());
  expect(red != bytes.end(), "sRGB fixture should contain red XYZ tag payload");
  const std::size_t redXyz = static_cast<std::size_t>(std::distance(bytes.begin(), red));
  writeI32(bytes, redXyz + 8, 0x00006fa3 + 500);
  writeI32(bytes, redXyz + 12, 0x000038f6 - 500);

  const ocl::coloragent::ProfileInspection inspection = ocl::coloragent::inspectProfile(bytes);
  expect(!ocl::coloragent::recognizeProfile(inspection, &registry), "nearby raw XYZ but out-of-tolerance xy should not be named sRGB");
}

void recognitionRequiresChromaticAdaptationSemantics() {
  const std::string profileDir = OCL_COLORAGENT_PROFILE_DIR;
  const ocl::coloragent::ProfileRegistry registry = ocl::coloragent::loadProfileRegistry(profileDir);
  std::vector<std::uint8_t> bytes = readBinaryFile(profileDir + "/srgb.icc");
  writeIdentityChad(bytes);

  const ocl::coloragent::ProfileInspection inspection = ocl::coloragent::inspectProfile(bytes);
  expect(inspection.hasChromaticAdaptation, "identity chad should still inspect as a chromatic adaptation matrix");
  expect(!ocl::coloragent::recognizeProfile(inspection, &registry), "D50-adapted sRGB colorants with identity chad should not be named sRGB");
}

void recognizesLegacyMatrixProfilesWithoutChad() {
  const std::string profileDir = OCL_COLORAGENT_PROFILE_DIR;
  const ocl::coloragent::ProfileRegistry registry = ocl::coloragent::loadProfileRegistry(profileDir);

  const std::vector<std::uint8_t> srgbTrc = srgbParametricTag();
  std::vector<std::uint8_t> srgb = iccWithTags({
    { "desc", descTag("Legacy sRGB") },
    { "cprt", textTag("OCL test fixture") },
    { "wtpt", xyzTag(0x0000f351, 0x00010000, 0x000116cc) },
    { "rXYZ", xyzTag(28579, 14582, 913) },
    { "gXYZ", xyzTag(25236, 46981, 6364) },
    { "bXYZ", xyzTag(9377, 3973, 46804) },
    { "rTRC", srgbTrc },
    { "gTRC", srgbTrc },
    { "bTRC", srgbTrc }
  });
  writeU32(srgb, 8, 0x02100000);
  const ocl::coloragent::ProfileInspection srgbInspection = ocl::coloragent::inspectProfile(srgb);
  const std::optional<ocl::coloragent::NamedProfileRecognition> srgbRecognized =
    ocl::coloragent::recognizeProfile(srgbInspection, &registry);
  expect(srgbRecognized.has_value(), "legacy sRGB matrix profile without chad should be recognized");
  expect(srgbRecognized->token == "srgb", "legacy sRGB recognition should return srgb");
  expect(!srgbRecognized->exactManifestMatch, "legacy sRGB should not be an exact manifest match");
  expect(srgbRecognized->structuralMatch, "legacy sRGB should be structural recognition");

  const std::vector<std::uint8_t> adobeTrc = gammaTag(2.19921875);
  std::vector<std::uint8_t> adobe = iccWithTags({
    { "desc", descTag("Legacy Adobe RGB") },
    { "cprt", textTag("OCL test fixture") },
    { "wtpt", xyzTag(0x0000f351, 0x00010000, 0x000116cc) },
    { "rXYZ", xyzTag(39957, 20388, 1277) },
    { "gXYZ", xyzTag(13451, 41004, 3991) },
    { "bXYZ", xyzTag(9782, 4144, 48825) },
    { "rTRC", adobeTrc },
    { "gTRC", adobeTrc },
    { "bTRC", adobeTrc }
  });
  writeU32(adobe, 8, 0x02100000);
  const ocl::coloragent::ProfileInspection adobeInspection = ocl::coloragent::inspectProfile(adobe);
  const std::optional<ocl::coloragent::NamedProfileRecognition> adobeRecognized =
    ocl::coloragent::recognizeProfile(adobeInspection, &registry);
  expect(adobeRecognized.has_value(), "legacy Adobe RGB matrix profile without chad should be recognized");
  expect(adobeRecognized->token == "adobe-rgb", "legacy Adobe RGB recognition should return adobe-rgb");
  expect(!adobeRecognized->exactManifestMatch, "legacy Adobe RGB should not be an exact manifest match");
  expect(adobeRecognized->structuralMatch, "legacy Adobe RGB should be structural recognition");
}

void recognizesNormalRommProfile() {
  const std::string profileDir = OCL_COLORAGENT_PROFILE_DIR;
  const ocl::coloragent::ProfileRegistry registry = ocl::coloragent::loadProfileRegistry(profileDir);
  const std::vector<std::uint8_t> rommTrc = rommParametricTag();
  const std::vector<std::uint8_t> romm = iccWithTags({
    { "desc", descTag("ROMM RGB ISO 22028-2:2013") },
    { "cprt", textTag("OCL test fixture") },
    { "wtpt", xyzTag(0x0000f6d6, 0x00010000, 0x0000d32d) },
    { "rXYZ", xyzTag(52276, 18877, 0) },
    { "gXYZ", xyzTag(8860, 46654, 0) },
    { "bXYZ", xyzTag(2054, 6, 54061) },
    { "rTRC", rommTrc },
    { "gTRC", rommTrc },
    { "bTRC", rommTrc },
    { "chad", identityChadTag() }
  });
  const ocl::coloragent::ProfileInspection inspection = ocl::coloragent::inspectProfile(romm);
  const std::optional<ocl::coloragent::NamedProfileRecognition> recognized =
    ocl::coloragent::recognizeProfile(inspection, &registry);
  expect(recognized.has_value(), "normal ROMM/ProPhoto profile should be recognized");
  expect(recognized->token == std::string(ocl::coloragent::kRommProfile), "normal ROMM profile should return romm");
  expect(!recognized->exactManifestMatch, "normal ROMM profile should not be an exact manifest match");
  expect(recognized->structuralMatch, "normal ROMM profile should be structural recognition");

  const ocl::coloragent::ProfileInspection linear =
    ocl::coloragent::inspectProfile(ocl::coloragent::rommLinearProfileIcc());
  const std::optional<ocl::coloragent::NamedProfileRecognition> recognizedLinear =
    ocl::coloragent::recognizeProfile(linear, &registry);
  expect(recognizedLinear.has_value(), "linear ROMM profile should still be recognized");
  expect(recognizedLinear->token == std::string(ocl::coloragent::kRommLinearProfile),
    "linear ROMM profile should remain romm@linear");
}

void recognizesAcesCgProfile() {
  const std::string profileDir = OCL_COLORAGENT_PROFILE_DIR;
  const ocl::coloragent::ProfileRegistry registry = ocl::coloragent::loadProfileRegistry(profileDir);
  const std::vector<std::uint8_t> linearTrc = gammaTag(1.0);
  const std::vector<std::uint8_t> acesCg = iccWithTags({
    { "desc", descTag("ACEScg Linear AP1") },
    { "cprt", textTag("OCL test fixture") },
    { "wtpt", xyzTag(0x0000f6d6, 0x00010000, 0x0000d32d) },
    { "rXYZ", xyzTag(45214, 18647, -396) },
    { "gXYZ", xyzTag(9816, 44018, 655) },
    { "bXYZ", xyzTag(8166, 2871, 53815) },
    { "rTRC", linearTrc },
    { "gTRC", linearTrc },
    { "bTRC", linearTrc },
    { "chad", d60ToD50ChadTag() }
  });
  const ocl::coloragent::ProfileInspection inspection = ocl::coloragent::inspectProfile(acesCg);
  const std::optional<ocl::coloragent::NamedProfileRecognition> recognized =
    ocl::coloragent::recognizeProfile(inspection, &registry);
  expect(recognized.has_value(), "ACEScg/AP1 linear profile should be recognized");
  expect(recognized->token == std::string(ocl::coloragent::kAcesAp1LinearProfile),
    "ACEScg/AP1 linear profile should return aces-ap1@linear");
  expect(!recognized->exactManifestMatch, "ACEScg/AP1 should not be an exact manifest match");
  expect(recognized->structuralMatch, "ACEScg/AP1 should be structural recognition");
}

void recognizesAdobeCmykProfile() {
  const std::vector<std::uint8_t> profile = ocl::coloragent::usWebCoatedSwopProfileIcc();
  expect(profile.size() == ocl::coloragent::kUsWebCoatedSwopProfileIccSize,
    "bundled SWOP profile should expose exact byte length");
  const ocl::coloragent::ProfileValidationResult validation =
    ocl::coloragent::validateAndNormalizeProfile(profile);
  expect(validation.valid(), "bundled SWOP profile should be admissible ICC material");
  expect(validation.identity == "icc-wB86zGgP1dH8u7GX", "bundled SWOP profile should keep stable ICC identity");
  const ocl::coloragent::ProfileInspection inspection = ocl::coloragent::inspectProfile(profile);
  expect(inspection.profileClass == "prtr", "bundled SWOP profile should inspect as an output profile");
  expect(inspection.colorSpace == "CMYK", "bundled SWOP profile should inspect as CMYK");
  expect(inspection.pcs == "Lab ", "bundled SWOP profile should inspect as Lab PCS");
  expect(inspection.description && *inspection.description == "U.S. Web Coated (SWOP) v2",
    "bundled SWOP profile should expose its profile description");
  const std::optional<ocl::coloragent::NamedProfileRecognition> recognized =
    ocl::coloragent::recognizeProfile(inspection);
  expect(recognized.has_value(), "bundled SWOP profile should be recognized as a named ColorAgent profile");
  expect(recognized->token == std::string(ocl::coloragent::kUsWebCoatedSwopProfile),
    "bundled SWOP recognition should return its output profile token");
}

ocl::coloragent::ColorFrameFormat rgbU8Format() {
  ocl::coloragent::ColorFrameFormat format;
  format.width = 1;
  format.height = 1;
  format.bitDepth = 8;
  format.sampleStorage = ocl::coloragent::SampleStorage::u8;
  format.bands = { "R", "G", "B" };
  return format;
}

ocl::coloragent::ColorFrameFormat grayU8Format() {
  ocl::coloragent::ColorFrameFormat format;
  format.width = 1;
  format.height = 1;
  format.bitDepth = 8;
  format.sampleStorage = ocl::coloragent::SampleStorage::u8;
  format.bands = { "L" };
  return format;
}

ocl::coloragent::SourceProfile srgbSourceProfile() {
  return ocl::coloragent::SourceProfile{
    std::span<const std::uint8_t>{},
    std::string(ocl::coloragent::kSrgbProfile)
  };
}

ocl::coloragent::SourceProfile srgbLinearSourceProfile() {
  return ocl::coloragent::SourceProfile{
    std::span<const std::uint8_t>{},
    std::string(ocl::coloragent::kSrgbLinearProfile)
  };
}

void transformsDefaultDecodedSamplesThroughExplicitTarget() {
  ocl::coloragent::TransformOptions options;
  options.destination.profile = std::string(ocl::coloragent::kSrgbLinearProfile);
  options.renderingIntent = ocl::coloragent::RenderingIntent::relativeColorimetric;
  options.blackPointCompensation = false;

  const ocl::coloragent::ColorTransformPlan plan =
    ocl::coloragent::compileColorTransform(rgbU8Format(), srgbSourceProfile(), options);
  expect(plan.profile == ocl::coloragent::kSrgbLinearProfile, "explicit target profile should be retained");
  expect(plan.renderingIntent == ocl::coloragent::RenderingIntent::relativeColorimetric,
    "transform plan should retain explicit rendering intent");
  expect(!plan.blackPointCompensation, "transform plan should retain explicit BPC setting");
  expect(plan.sourceProfileRecognized, "explicit sRGB source profile should be recognized");
  expect(plan.transformRequired, "encoded sRGB source should require decoding to linear sRGB");
  expect(plan.transformAvailable, "explicit sRGB source should compile an executable transform");
  expect(plan.transformProgram != nullptr, "explicit sRGB source should compile a TransformProgram");
  expect(plan.transformProgram->kind == ocl::coloragent::TransformProgramKind::matrixShaperRgb,
    "explicit sRGB source should compile an RGB matrix-shaper program");
  expect(plan.transformProgram->identity.rfind("tpg-", 0) == 0,
    "TransformProgram should expose a stable program identity");
  expect(plan.transformProgram->serialized.find("program_kind=matrix-shaper-rgb") != std::string::npos,
    "TransformProgram should serialize its program kind");
  expect(plan.transformProgram->operations.size() == 4,
    "RGB TransformProgram should expose transfer, source matrix, destination matrix, and output operations");
  expect(ocl::coloragent::transformProgramOperationCount(*plan.transformProgram) == 4,
    "TransformProgram inspection helper should expose operation count");
  expect(
    ocl::coloragent::transformProgramOperationKind(*plan.transformProgram, 0) ==
      ocl::coloragent::TransformProgramOperationKind::inputTransferCurves,
    "TransformProgram inspection helper should expose operation kind by index"
  );
  expect(!ocl::coloragent::transformProgramOperationKind(*plan.transformProgram, 99).has_value(),
    "TransformProgram inspection helper should reject out-of-range operation indexes");
  ocl::coloragent::TransformProgramOperation lutOperation;
  lutOperation.kind = ocl::coloragent::TransformProgramOperationKind::lutClut;
  lutOperation.clut.inputChannels = 3;
  lutOperation.clut.outputChannels = 3;
  lutOperation.clut.gridPoints = { 17, 17, 17 };
  lutOperation.clut.values = { 0.0, 0.0, 0.0, 1.0, 1.0, 1.0 };
  lutOperation.clut.interpolation = ocl::coloragent::TransformProgramInterpolation::tetrahedral;
  expect(lutOperation.clut.gridPoints.size() == 3 && lutOperation.clut.values.size() == 6,
    "TransformProgram should expose a LUT RGB CLUT payload shape");
  expect(plan.identityInput.find("evidence") == std::string::npos,
    "transform identity input should not include ingress evidence");
  expect(plan.identityInput.find("destination_profile=srgb@linear") != std::string::npos,
    "transform identity input should include explicit destination profile");
  expect(plan.identityInput.find("destination_encoding=linear") != std::string::npos,
    "transform identity input should include destination encoding");
  expect(plan.identityInput.find("destination_channels=rgb") != std::string::npos,
    "transform identity input should include destination channel layout");
  expect(plan.identityInput.find("destination_storage=f64") != std::string::npos,
    "transform identity input should include destination sample storage");
  expect(plan.identityInput.find("rendering_intent=relative-colorimetric") != std::string::npos,
    "transform identity input should include rendering intent");
  expect(plan.identityInput.find("black_point_compensation=false") != std::string::npos,
    "transform identity input should include BPC setting");
  expect(plan.reason.find("source profile compiled to ColorAgent TransformProgram") != std::string::npos,
    "transform reason should describe compiled program work");

  const ocl::coloragent::ColorTransformPlan sameSourcePlan =
    ocl::coloragent::compileColorTransform(rgbU8Format(), srgbSourceProfile(), options);
  expect(sameSourcePlan.identityInput == plan.identityInput,
    "same selected source profile should produce the same transform identity input");
  expect(sameSourcePlan.transformProgram && sameSourcePlan.transformProgram->identity == plan.transformProgram->identity,
    "same selected source profile should produce the same TransformProgram identity");

  const std::array<double, 3> red = ocl::coloragent::transformDecodedRgb(plan, rgbU8Format(), 255, 0, 0);
  expectClose(red[0], 1.0, 1e-12, "explicit sRGB red should enter linear target red");
  expectClose(red[1], 0.0, 1e-12, "explicit sRGB red should not leak green");
  expectClose(red[2], 0.0, 1e-12, "explicit sRGB red should not leak blue");

  const std::array<double, 3> gray = ocl::coloragent::transformDecodedGray(plan, grayU8Format(), 255);
  expectClose(gray[0], 1.0, 0.0005, "explicit sRGB gray should enter linear target red");
  expectClose(gray[1], 1.0, 0.0005, "explicit sRGB gray should enter linear target green");
  expectClose(gray[2], 1.0, 0.0005, "explicit sRGB gray should enter linear target blue");
  expectClose(ocl::coloragent::transformDecodedAlpha(rgbU8Format(), 128), 128.0 / 255.0, 1e-12,
    "alpha should be normalized without color transformation");

  std::vector<std::uint8_t> source = {
    255, 0, 0,
    0, 255, 0,
    0, 0, 255
  };
  std::vector<double> output(9, -1.0);
  ocl::coloragent::BufferView sourceView;
  sourceView.data = source.data();
  sourceView.byteLength = source.size();
  sourceView.pixelStride = 3;
  sourceView.rowStride = 9;
  sourceView.width = 3;
  sourceView.height = 1;
  sourceView.format.width = 3;
  sourceView.format.height = 1;
  sourceView.format.bitDepth = 8;
  sourceView.format.sampleStorage = ocl::coloragent::SampleStorage::u8;
  sourceView.format.channelLayout = ocl::coloragent::ChannelLayout::rgb;

  ocl::coloragent::BufferView outputView;
  outputView.data = output.data();
  outputView.byteLength = output.size() * sizeof(double);
  outputView.pixelStride = 3 * sizeof(double);
  outputView.rowStride = outputView.pixelStride * 3;
  outputView.width = 3;
  outputView.height = 1;
  outputView.format.width = 3;
  outputView.format.height = 1;
  outputView.format.bitDepth = 64;
  outputView.format.sampleStorage = ocl::coloragent::SampleStorage::f64;
  outputView.format.channelLayout = ocl::coloragent::ChannelLayout::rgb;

  const ocl::coloragent::ExecutionResult result =
    ocl::coloragent::executeTransformProgram(*plan.transformProgram, sourceView, outputView);
  expect(result.ok(), "TransformProgram BufferView execution should succeed for CPU pointer RGB u8 to RGB f64");
  expect(result.report.executor == "scalar-cpu", "BufferView execution report should identify scalar CPU");
  expect(result.report.conformance == "reference", "BufferView execution report should identify reference conformance");
  expect(result.report.transformProgramIdentity == plan.transformProgram->identity,
    "BufferView execution report should retain TransformProgram identity");
  expect(ocl::coloragent::durableRenderingEligible(ocl::coloragent::ExecutionPolicy{}, result),
    "reference TransformProgram execution should be durable-rendering eligible");
  ocl::coloragent::ExecutionPolicy implementationDefinedPolicy;
  implementationDefinedPolicy.conformance = ocl::coloragent::ExecutionConformance::implementationDefined;
  expect(!ocl::coloragent::durableRenderingEligible(implementationDefinedPolicy, result),
    "implementation-defined execution should not be durable-rendering eligible");
  expectClose(output[0], red[0], 1e-12, "BufferView execution should transform red channel");
  expectClose(output[1], red[1], 1e-12, "BufferView execution should transform green channel for red pixel");
  expectClose(output[2], red[2], 1e-12, "BufferView execution should transform blue channel for red pixel");

  ocl::coloragent::TransformOptions f32Options = options;
  f32Options.destination.sampleStorage = ocl::coloragent::SampleStorage::f32;
  const ocl::coloragent::ColorTransformPlan f32Plan =
    ocl::coloragent::compileColorTransform(rgbU8Format(), srgbSourceProfile(), f32Options);
  expect(f32Plan.transformProgram != nullptr, "explicit sRGB source should compile a linear RGB f32 TransformProgram");
  std::vector<float> f32Output(9, -1.0f);
  ocl::coloragent::BufferView f32OutputView = outputView;
  f32OutputView.data = f32Output.data();
  f32OutputView.byteLength = f32Output.size() * sizeof(float);
  f32OutputView.pixelStride = 3 * sizeof(float);
  f32OutputView.rowStride = f32OutputView.pixelStride * 3;
  f32OutputView.format.bitDepth = 32;
  f32OutputView.format.sampleStorage = ocl::coloragent::SampleStorage::f32;
  const ocl::coloragent::ExecutionResult f32Result =
    ocl::coloragent::executeTransformProgram(*f32Plan.transformProgram, sourceView, f32OutputView);
  expect(f32Result.ok(), "TransformProgram BufferView execution should succeed for CPU pointer RGB u8 to RGB f32");
  expectClose(f32Output[0], static_cast<float>(red[0]), 0.000001, "BufferView f32 execution should transform red channel");
  expectClose(f32Output[1], static_cast<float>(red[1]), 0.000001, "BufferView f32 execution should transform green channel for red pixel");
  expectClose(f32Output[2], static_cast<float>(red[2]), 0.000001, "BufferView f32 execution should transform blue channel for red pixel");

  ocl::coloragent::TransformProgram reorderedProgram = *plan.transformProgram;
  std::swap(reorderedProgram.operations[1], reorderedProgram.operations[2]);
  const ocl::coloragent::ExecutionResult reorderedResult =
    ocl::coloragent::executeTransformProgram(reorderedProgram, sourceView, outputView);
  expect(reorderedResult.status == ocl::coloragent::ExecutionStatus::unsupported,
    "TransformProgram execution should reject reordered matrix-shaper operations");

  ocl::coloragent::TransformProgram duplicateProgram = *plan.transformProgram;
  duplicateProgram.operations.insert(duplicateProgram.operations.begin() + 1, duplicateProgram.operations.front());
  const ocl::coloragent::ExecutionResult duplicateResult =
    ocl::coloragent::executeTransformProgram(duplicateProgram, sourceView, outputView);
  expect(duplicateResult.status == ocl::coloragent::ExecutionStatus::unsupported,
    "TransformProgram execution should reject duplicate matrix-shaper operations");

  ocl::coloragent::BufferView graySourceView = sourceView;
  graySourceView.format.channelLayout = ocl::coloragent::ChannelLayout::gray;
  const ocl::coloragent::ExecutionResult graySourceResult =
    ocl::coloragent::executeTransformProgram(*plan.transformProgram, graySourceView, outputView);
  expect(graySourceResult.status == ocl::coloragent::ExecutionStatus::invalidBuffer,
    "TransformProgram execution should reject source channel layout mismatches");

  ocl::coloragent::BufferView invalidDepthSourceView = sourceView;
  invalidDepthSourceView.format.bitDepth = 16;
  const ocl::coloragent::ExecutionResult invalidDepthResult =
    ocl::coloragent::executeTransformProgram(*plan.transformProgram, invalidDepthSourceView, outputView);
  expect(invalidDepthResult.status == ocl::coloragent::ExecutionStatus::invalidBuffer,
    "TransformProgram execution should reject u8 sources declared with 16-bit depth");

  ocl::coloragent::TransformProgram lutProgram = *plan.transformProgram;
  lutProgram.kind = ocl::coloragent::TransformProgramKind::lutRgb;
  lutProgram.operations.push_back(lutOperation);
  const ocl::coloragent::ExecutionResult lutResult =
    ocl::coloragent::executeTransformProgram(lutProgram, sourceView, outputView);
  expect(lutResult.status == ocl::coloragent::ExecutionStatus::unsupported,
    "scalar CPU backend should reject malformed LUT RGB topology");

  ocl::coloragent::ExecutionPolicy gpuPolicy;
  gpuPolicy.executor = ocl::coloragent::ExecutionExecutor::gpu;
  const ocl::coloragent::ExecutionResult gpuResult =
    ocl::coloragent::executeTransformProgram(*plan.transformProgram, sourceView, outputView, gpuPolicy);
  expect(gpuResult.status == ocl::coloragent::ExecutionStatus::unsupported,
    "hwsbox should report GPU TransformProgram execution as unsupported");
  expect(gpuResult.report.transformProgramIdentity == plan.transformProgram->identity,
    "unsupported execution report should still carry TransformProgram identity");
}

ocl::coloragent::ToneCurveInfo identityToneCurveInfo() {
  ocl::coloragent::ToneCurveInfo curve;
  curve.kind = ocl::coloragent::ToneCurveKind::identity;
  return curve;
}

ocl::coloragent::Matrix3 identityMatrix3() {
  return { {
    1.0, 0.0, 0.0,
    0.0, 1.0, 0.0,
    0.0, 0.0, 1.0
  } };
}

std::uint32_t testChannelCount(ocl::coloragent::ChannelLayout layout) {
  switch (layout) {
    case ocl::coloragent::ChannelLayout::gray:
      return 1;
    case ocl::coloragent::ChannelLayout::rgb:
    case ocl::coloragent::ChannelLayout::xyz:
    case ocl::coloragent::ChannelLayout::lab:
      return 3;
    case ocl::coloragent::ChannelLayout::rgba:
    case ocl::coloragent::ChannelLayout::cmyk:
      return 4;
  }
  return 0;
}

void setTestStageContract(
  ocl::coloragent::TransformProgramOperation& operation,
  ocl::coloragent::ChannelLayout input,
  ocl::coloragent::ChannelLayout output
) {
  operation.inputChannelLayout = input;
  operation.outputChannelLayout = output;
  operation.inputChannelCount = testChannelCount(input);
  operation.outputChannelCount = testChannelCount(output);
}

void executesTetrahedralLutInterpolation() {
  ocl::coloragent::TransformProgram program;
  program.kind = ocl::coloragent::TransformProgramKind::lutRgb;
  program.identity = "manual-tetrahedral-lut";
  program.destination.profile = std::string(ocl::coloragent::kSrgbLinearProfile);
  program.destination.transferEncoding = ocl::coloragent::TransferEncoding::linear;
  program.destination.channelLayout = ocl::coloragent::ChannelLayout::rgb;
  program.destination.sampleStorage = ocl::coloragent::SampleStorage::f64;

  ocl::coloragent::TransformProgramOperation inputCurves;
  inputCurves.kind = ocl::coloragent::TransformProgramOperationKind::inputTransferCurves;
  inputCurves.stageRole = ocl::coloragent::TransformProgramStageRole::iccAtoBInputCurves;
  inputCurves.label = "manual-a-curves";
  setTestStageContract(inputCurves, ocl::coloragent::ChannelLayout::rgb, ocl::coloragent::ChannelLayout::rgb);
  inputCurves.curves = { identityToneCurveInfo(), identityToneCurveInfo(), identityToneCurveInfo() };
  program.operations.push_back(inputCurves);

  ocl::coloragent::TransformProgramOperation clut;
  clut.kind = ocl::coloragent::TransformProgramOperationKind::lutClut;
  clut.stageRole = ocl::coloragent::TransformProgramStageRole::iccAtoBClut;
  clut.label = "manual-a2b-clut";
  setTestStageContract(clut, ocl::coloragent::ChannelLayout::rgb, ocl::coloragent::ChannelLayout::rgb);
  clut.matrix = identityMatrix3();
  clut.clut.inputChannels = 3;
  clut.clut.outputChannels = 3;
  clut.clut.gridPoints = { 2, 2, 2 };
  clut.clut.values = {
    0.0, 0.0, 0.0,
    0.0, 0.0, 0.0,
    0.0, 0.0, 0.0,
    0.0, 0.0, 0.0,
    0.0, 0.0, 0.0,
    0.0, 0.0, 0.0,
    0.0, 0.0, 0.0,
    1.0, 1.0, 1.0
  };
  clut.clut.interpolation = ocl::coloragent::TransformProgramInterpolation::tetrahedral;
  program.operations.push_back(clut);

  ocl::coloragent::TransformProgramOperation outputCurves = inputCurves;
  outputCurves.stageRole = ocl::coloragent::TransformProgramStageRole::iccAtoBOutputCurves;
  outputCurves.label = "manual-b-curves";
  setTestStageContract(outputCurves, ocl::coloragent::ChannelLayout::xyz, ocl::coloragent::ChannelLayout::xyz);
  program.operations.push_back(outputCurves);

  ocl::coloragent::TransformProgramOperation pcsToDestination;
  pcsToDestination.kind = ocl::coloragent::TransformProgramOperationKind::pcsD50ToDestinationMatrix;
  pcsToDestination.stageRole = ocl::coloragent::TransformProgramStageRole::pcsD50ToDestinationMatrix;
  pcsToDestination.label = "pcs-to-destination";
  setTestStageContract(pcsToDestination, ocl::coloragent::ChannelLayout::xyz, ocl::coloragent::ChannelLayout::rgb);
  pcsToDestination.matrix = identityMatrix3();
  program.operations.push_back(pcsToDestination);

  ocl::coloragent::TransformProgramOperation outputEncoding;
  outputEncoding.kind = ocl::coloragent::TransformProgramOperationKind::outputEncoding;
  outputEncoding.stageRole = ocl::coloragent::TransformProgramStageRole::outputEncoding;
  outputEncoding.label = "linear-output";
  setTestStageContract(outputEncoding, ocl::coloragent::ChannelLayout::rgb, ocl::coloragent::ChannelLayout::rgb);
  outputEncoding.transferEncoding = ocl::coloragent::TransferEncoding::linear;
  outputEncoding.transferFunction = "linear";
  program.operations.push_back(outputEncoding);

  std::array<double, 3> source{ 0.6, 0.3, 0.2 };
  std::array<double, 3> output{};
  ocl::coloragent::BufferView sourceView;
  sourceView.data = source.data();
  sourceView.byteLength = source.size() * sizeof(double);
  sourceView.pixelStride = source.size() * sizeof(double);
  sourceView.rowStride = sourceView.pixelStride;
  sourceView.width = 1;
  sourceView.height = 1;
  sourceView.format.width = 1;
  sourceView.format.height = 1;
  sourceView.format.bitDepth = 64;
  sourceView.format.sampleStorage = ocl::coloragent::SampleStorage::f64;
  sourceView.format.channelLayout = ocl::coloragent::ChannelLayout::rgb;
  ocl::coloragent::BufferView destination = sourceView;
  destination.data = output.data();
  destination.byteLength = output.size() * sizeof(double);

  const ocl::coloragent::ExecutionResult tetrahedralResult =
    ocl::coloragent::executeTransformProgram(program, sourceView, destination);
  expect(tetrahedralResult.ok(), "tetrahedral LUT TransformProgram should execute");
  expectClose(output[0], 0.2, 0.0000001, "tetrahedral LUT red should follow selected tetrahedron");
  expectClose(output[1], 0.2, 0.0000001, "tetrahedral LUT green should follow selected tetrahedron");
  expectClose(output[2], 0.2, 0.0000001, "tetrahedral LUT blue should follow selected tetrahedron");

  program.operations[1].clut.interpolation = ocl::coloragent::TransformProgramInterpolation::linear;
  output = {};
  const ocl::coloragent::ExecutionResult linearResult =
    ocl::coloragent::executeTransformProgram(program, sourceView, destination);
  expect(linearResult.ok(), "linear LUT TransformProgram should execute");
  expectClose(output[0], 0.036, 0.0000001, "linear LUT red should use trilinear corner weight");
  expectClose(output[1], 0.036, 0.0000001, "linear LUT green should use trilinear corner weight");
  expectClose(output[2], 0.036, 0.0000001, "linear LUT blue should use trilinear corner weight");
}

void directA2BEvaluatorHonorsClutInterpolation() {
  ocl::coloragent::detail::RgbA2B evaluator;
  evaluator.typeSignature = "manual";
  evaluator.inputCurves = { identityToneCurveInfo(), identityToneCurveInfo(), identityToneCurveInfo() };
  evaluator.inputMatrix = identityMatrix3();
  evaluator.outputCurves = { identityToneCurveInfo(), identityToneCurveInfo(), identityToneCurveInfo() };
  ocl::coloragent::detail::A2BClut clut;
  clut.gridPoints = { 2, 2, 2 };
  clut.values = {
    0.0, 0.0, 0.0,
    0.0, 0.0, 0.0,
    0.0, 0.0, 0.0,
    0.0, 0.0, 0.0,
    0.0, 0.0, 0.0,
    0.0, 0.0, 0.0,
    0.0, 0.0, 0.0,
    1.0, 1.0, 1.0
  };
  clut.interpolation = ocl::coloragent::TransformProgramInterpolation::tetrahedral;
  evaluator.clut = clut;

  const std::array<double, 3> tetrahedral =
    ocl::coloragent::detail::evaluateRgbA2B(evaluator, { 0.6, 0.3, 0.2 });
  expectClose(tetrahedral[0], 0.2, 0.0000001, "direct A2B tetrahedral red should follow selected tetrahedron");
  expectClose(tetrahedral[1], 0.2, 0.0000001, "direct A2B tetrahedral green should follow selected tetrahedron");
  expectClose(tetrahedral[2], 0.2, 0.0000001, "direct A2B tetrahedral blue should follow selected tetrahedron");
  const ocl::coloragent::TransformProgramClut lowered =
    ocl::coloragent::detail::transformProgramClutFromA2B(*evaluator.clut);
  expect(lowered.interpolation == ocl::coloragent::TransformProgramInterpolation::tetrahedral,
    "A2B CLUT lowering should preserve interpolation mode");

  evaluator.clut->interpolation = ocl::coloragent::TransformProgramInterpolation::linear;
  const std::array<double, 3> linear =
    ocl::coloragent::detail::evaluateRgbA2B(evaluator, { 0.6, 0.3, 0.2 });
  expectClose(linear[0], 0.036, 0.0000001, "direct A2B linear red should use trilinear corner weight");
  expectClose(linear[1], 0.036, 0.0000001, "direct A2B linear green should use trilinear corner weight");
  expectClose(linear[2], 0.036, 0.0000001, "direct A2B linear blue should use trilinear corner weight");
}

void parsesRgbA2BAsGenericPipeline() {
  const std::vector<std::uint8_t> tag = identityMft1A2BTag(4);
  const std::optional<ocl::coloragent::detail::IccStagePipeline> pipeline =
    ocl::coloragent::detail::parseRgbA2BPipeline(tag);
  expect(pipeline.has_value(), "RGB A2B tag should parse as a generic ICC stage pipeline");
  expect(pipeline->typeSignature == "mft1", "pipeline should preserve the source tag type");
  expect(pipeline->input.domain == ocl::coloragent::detail::IccValueDomain::device &&
      pipeline->input.channelModel == ocl::coloragent::ChannelLayout::rgb &&
      pipeline->output.domain == ocl::coloragent::detail::IccValueDomain::pcs &&
      !pipeline->output.channelModel.has_value(),
    "RGB A2B tag pipeline should describe RGB device input and leave PCS model to the profile");
  expect(pipeline->input.channelCount == 3 && pipeline->output.channelCount == 3,
    "RGB A2B pipeline should expose three-channel endpoints");
  expect(!pipeline->stages.empty(), "RGB A2B pipeline should expose executable stages");

  const ocl::coloragent::detail::IccPipelineStage& inputCurves = pipeline->stages.front();
  expect(inputCurves.kind == ocl::coloragent::detail::IccPipelineStageKind::curveSet,
    "RGB A2B first stage should be the input curve set");
  expect(inputCurves.input.domain == ocl::coloragent::detail::IccValueDomain::device &&
      inputCurves.output.domain == ocl::coloragent::detail::IccValueDomain::device &&
      inputCurves.input.channelModel == ocl::coloragent::ChannelLayout::rgb &&
      inputCurves.output.channelModel == ocl::coloragent::ChannelLayout::rgb,
    "RGB A2B input curves should keep RGB stage shape");
  expect(inputCurves.curves.size() == 3 &&
      inputCurves.input.channelCount == 3 &&
      inputCurves.output.channelCount == 3,
    "RGB A2B input curves should expose three curve channels");

  const auto clutStage = std::find_if(
    pipeline->stages.begin(),
    pipeline->stages.end(),
    [](const ocl::coloragent::detail::IccPipelineStage& stage) {
      return stage.kind == ocl::coloragent::detail::IccPipelineStageKind::clut;
    }
  );
  expect(clutStage != pipeline->stages.end(), "RGB A2B pipeline should expose its CLUT stage");
  expect(clutStage->clut.inputChannels == 3 && clutStage->clut.outputChannels == 3,
    "RGB A2B CLUT should preserve parsed channel arity");
  expect(clutStage->input.domain == ocl::coloragent::detail::IccValueDomain::unspecified &&
      clutStage->output.domain == ocl::coloragent::detail::IccValueDomain::unspecified &&
      !clutStage->input.channelModel.has_value() &&
      !clutStage->output.channelModel.has_value(),
    "RGB A2B CLUT should not fabricate stage domains or channel models from tag bytes alone");
  expect(clutStage->clut.gridPoints == std::vector<std::uint32_t>({ 4, 4, 4 }),
    "RGB A2B CLUT should preserve per-axis grid dimensions");

  const ocl::coloragent::detail::IccPipelineStage& outputCurves = pipeline->stages.back();
  expect(outputCurves.kind == ocl::coloragent::detail::IccPipelineStageKind::curveSet,
    "RGB A2B final stage should be the output curve set");
  expect(outputCurves.input.domain == ocl::coloragent::detail::IccValueDomain::pcs &&
      outputCurves.output.domain == ocl::coloragent::detail::IccValueDomain::pcs &&
      !outputCurves.input.channelModel.has_value() &&
      !outputCurves.output.channelModel.has_value(),
    "RGB A2B output curves should describe PCS domain without choosing XYZ or Lab");
}

void parsesPcsToCmykB2AAsGenericPipeline() {
  const std::vector<std::uint8_t> profile = ocl::coloragent::usWebCoatedSwopProfileIcc();
  const std::size_t offset = tagPayloadOffset(profile, "B2A0");
  const std::size_t size = tagPayloadSize(profile, "B2A0");
  const std::optional<ocl::coloragent::detail::IccStagePipeline> pipeline =
    ocl::coloragent::detail::parsePcsToCmykB2APipeline(
      std::span<const std::uint8_t>(profile.data() + offset, size)
    );
  expect(pipeline.has_value(), "CMYK B2A tag should parse as a generic ICC stage pipeline");
  expect(pipeline->input.domain == ocl::coloragent::detail::IccValueDomain::pcs &&
      !pipeline->input.channelModel.has_value() &&
      pipeline->output.domain == ocl::coloragent::detail::IccValueDomain::device &&
      pipeline->output.channelModel == ocl::coloragent::ChannelLayout::cmyk,
    "CMYK B2A tag pipeline should leave PCS model to the profile and describe CMYK device output");
  expect(pipeline->input.channelCount == 3 && pipeline->output.channelCount == 4,
    "CMYK B2A pipeline should expose three-to-four-channel endpoints");

  const auto clutStage = std::find_if(
    pipeline->stages.begin(),
    pipeline->stages.end(),
    [](const ocl::coloragent::detail::IccPipelineStage& stage) {
      return stage.kind == ocl::coloragent::detail::IccPipelineStageKind::clut;
    }
  );
  expect(clutStage != pipeline->stages.end(), "CMYK B2A pipeline should expose a CLUT stage");
  expect(clutStage->input.domain == ocl::coloragent::detail::IccValueDomain::unspecified &&
      !clutStage->input.channelModel.has_value() &&
      clutStage->output.domain == ocl::coloragent::detail::IccValueDomain::device &&
      clutStage->output.channelModel == ocl::coloragent::ChannelLayout::cmyk,
    "CMYK B2A CLUT should avoid guessing its input and carry CMYK output shape");
  expect(clutStage->clut.inputChannels == 3 && clutStage->clut.outputChannels == 4,
    "CMYK B2A CLUT should preserve parsed channel arity");
  expect(clutStage->clut.gridPoints.size() == 3 &&
      clutStage->clut.values.size() >= clutStage->clut.outputChannels,
    "CMYK B2A CLUT should expose bounded grid metadata and sampled values");

  const ocl::coloragent::detail::IccPipelineStage& outputCurves = pipeline->stages.back();
  expect(outputCurves.kind == ocl::coloragent::detail::IccPipelineStageKind::curveSet,
    "CMYK B2A final stage should be the output curve set");
  expect(outputCurves.input.domain == ocl::coloragent::detail::IccValueDomain::device &&
      outputCurves.output.domain == ocl::coloragent::detail::IccValueDomain::device &&
      outputCurves.input.channelModel == ocl::coloragent::ChannelLayout::cmyk &&
      outputCurves.output.channelModel == ocl::coloragent::ChannelLayout::cmyk,
    "CMYK B2A output curves should keep CMYK stage shape");
  expect(outputCurves.curves.size() == 4 &&
      outputCurves.input.channelCount == 4 &&
      outputCurves.output.channelCount == 4,
    "CMYK B2A output curves should expose four destination channels");
}

void compilesSourceIccMatrixTransform() {
  const std::vector<std::uint8_t> srgb = ocl::coloragent::srgbProfileIcc();
  ocl::coloragent::SourceProfile sourceProfile;
  sourceProfile.iccProfile = srgb;

  ocl::coloragent::TransformOptions options;
  options.destination.profile = std::string(ocl::coloragent::kRec2020LinearProfile);

  const ocl::coloragent::ColorTransformPlan plan =
    ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, options);
  expect(plan.profile == ocl::coloragent::kRec2020LinearProfile, "source ICC transform should retain explicit Rec.2020 target");
  expect(plan.sourceProfileRecognized, "sRGB source ICC should be recognized for RGB samples");
  expect(plan.transformRequired, "explicit source ICC should require transform work");
  expect(plan.transformAvailable, "matrix/TRC source ICC should compile an executable transform");
  expect(plan.transformProgram != nullptr, "matrix/TRC source ICC should compile a TransformProgram");
  expect(plan.transformProgram->destination.profile == ocl::coloragent::kRec2020LinearProfile,
    "TransformProgram should retain destination profile");
  expect(plan.transformProgram->operations[1].kind == ocl::coloragent::TransformProgramOperationKind::sourceToPcsD50Matrix,
    "TransformProgram should expose its source-to-PCS matrix operation");
  expect(plan.transformProgram->operations[2].kind == ocl::coloragent::TransformProgramOperationKind::pcsD50ToDestinationMatrix,
    "TransformProgram should expose its PCS-to-destination matrix operation");
  expect(plan.identityInput.find("evidence") == std::string::npos,
    "source ICC transform identity input should not include ingress evidence");
  expect(plan.identityInput.find("source_profile=icc-3sJzRao8ySW6TFeth") != std::string::npos,
    "source ICC transform identity input should include validated source profile identity");
  expect(plan.identityInput.find("destination_profile=rec2020@linear") != std::string::npos,
    "source ICC transform identity input should include explicit destination profile");
  expect(plan.identityInput.find("executor=") == std::string::npos,
    "TransformProgram identity input should not include executor identity");
  const auto* encodedNamed = std::get_if<ocl::coloragent::NamedColorSpace>(&plan.encodedColour);
  expect(encodedNamed != nullptr,
    "known conduit target should expose named ColorSpace");
  expect(encodedNamed && encodedNamed->encoding.str() == ocl::coloragent::kRec2020LinearProfile,
    "Rec.2020 target should retain its named profile identity");

  const std::array<double, 3> white =
    ocl::coloragent::transformDecodedRgb(plan, rgbU8Format(), 255, 255, 255);
  expectClose(white[0], 1.0, 0.0005, "ICC transform should preserve white red");
  expectClose(white[1], 1.0, 0.0005, "ICC transform should preserve white green");
  expectClose(white[2], 1.0, 0.0005, "ICC transform should preserve white blue");

  const std::array<double, 3> red =
    ocl::coloragent::transformDecodedRgb(plan, rgbU8Format(), 255, 0, 0);
  expect(red[0] > red[1] && red[0] > red[2], "ICC transformed sRGB red should remain red-dominant");
  expect(red[1] > 0.0 && red[2] > 0.0, "sRGB to Rec.2020 transform should not be a channel copy");

  ocl::coloragent::TransformOptions directOutput;
  directOutput.destination.profile = std::string(ocl::coloragent::kSrgbProfile);
  directOutput.destination.transferEncoding = ocl::coloragent::TransferEncoding::profileEncoded;
  directOutput.destination.channelLayout = ocl::coloragent::ChannelLayout::rgb;
  directOutput.destination.sampleStorage = ocl::coloragent::SampleStorage::u8;
  const ocl::coloragent::ColorTransformPlan directPlan =
    ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, directOutput);
  expect(directPlan.transformProgram != nullptr, "direct output transform should still compile a TransformProgram");
  expect(directPlan.transformProgram->identity != plan.transformProgram->identity,
    "different destination output contract should produce a distinct TransformProgram identity");
  expect(directPlan.transformProgram->operations.size() == 4,
    "encoded output TransformProgram should expose colour transform and output encoding operations");
  expect(directPlan.transformProgram->operations.back().kind == ocl::coloragent::TransformProgramOperationKind::outputEncoding,
    "direct output TransformProgram should expose output encoding as an operation");
  expect(directPlan.transformProgram->operations.back().transferFunction == "srgb-iec61966-2-1",
    "direct output TransformProgram should name the destination profile output transfer function");
  expect(directPlan.identityInput.find("destination_profile=srgb") != std::string::npos,
    "direct output identity should include destination profile");
  expect(directPlan.identityInput.find("destination_encoding=profile-encoded") != std::string::npos,
    "direct output identity should include profile-encoded destination transfer");
  expect(directPlan.identityInput.find("destination_channels=rgb") != std::string::npos,
    "direct output identity should include RGB destination layout");
  expect(directPlan.identityInput.find("destination_storage=u8") != std::string::npos,
    "direct output identity should include u8 destination storage");

  ocl::coloragent::TransformOptions absoluteIntent = options;
  absoluteIntent.renderingIntent = ocl::coloragent::RenderingIntent::absoluteColorimetric;
  const ocl::coloragent::ColorTransformPlan absolutePlan =
    ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, absoluteIntent);
  expect(!absolutePlan.transformAvailable && absolutePlan.transformProgram == nullptr,
    "unsupported rendering intents must not compile an executable TransformProgram");
  expect(absolutePlan.reason.find("relative-colorimetric") != std::string::npos,
    "unsupported rendering intent rejection should explain the implemented subset");

  ocl::coloragent::TransformOptions bpc = options;
  bpc.blackPointCompensation = true;
  const ocl::coloragent::ColorTransformPlan bpcPlan =
    ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, bpc);
  expect(!bpcPlan.transformAvailable && bpcPlan.transformProgram == nullptr,
    "unsupported BPC policy must not compile an executable TransformProgram");
}

void lowersMatrixTrcTransformToColorProgramTargetSourcePath() {
  ocl::coloragent::SourceProfile sourceProfile;
  sourceProfile.token = std::string(ocl::coloragent::kAdobeRgbProfile);

  ocl::coloragent::TransformOptions options;
  options.destination.profile = std::string(ocl::coloragent::kRec2020LinearProfile);
  options.destination.transferEncoding = ocl::coloragent::TransferEncoding::linear;
  const ocl::coloragent::ColorTransformPlan plan =
    ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, options);
  expect(plan.transformProgram != nullptr,
    "matrix/TRC ICC proof should compile a resolved TransformProgram");

  ocl::coloragent::ColorProgram lowered;
  expect(ocl::coloragent::lowerTransformProgramToColorProgram(*plan.transformProgram, lowered).ok(),
    "matrix/TRC TransformProgram should lower to a ColorProgram");
  expect(lowered.inputDomain == ocl::coloragent::ColorProgramDomain::resolvedEncodedRgb,
    "lowered ICC ColorProgram should consume resolved encoded RGB values");
  expect(lowered.outputDomain == ocl::coloragent::ColorProgramDomain::resolvedLinearRgb,
    "linear destination ICC ColorProgram should produce resolved linear RGB values");
  expect(lowered.operations.size() == 3,
    "linear matrix/TRC lowering should expose decode, source matrix and destination matrix stages");
  expect(lowered.operations[0].kind == ocl::coloragent::ColorProgramOperationKind::transferDecodeTriplet,
    "lowered ICC ColorProgram should decode source transfer curves first");
  expect(lowered.operations[1].kind == ocl::coloragent::ColorProgramOperationKind::matrix3x3,
    "lowered ICC ColorProgram should inline the source-to-PCS matrix");
  expect(lowered.operations[2].kind == ocl::coloragent::ColorProgramOperationKind::matrix3x3,
    "lowered ICC ColorProgram should inline the PCS-to-destination matrix");
  expect(lowered.operations[1].inputDomain == ocl::coloragent::ColorProgramDomain::resolvedLinearRgb &&
      lowered.operations[1].outputDomain == ocl::coloragent::ColorProgramDomain::d50LinearXyz,
    "source matrix should carry resolved-linear-RGB to D50-XYZ domain semantics");
  expect(lowered.operations[2].inputDomain == ocl::coloragent::ColorProgramDomain::d50LinearXyz &&
      lowered.operations[2].outputDomain == ocl::coloragent::ColorProgramDomain::resolvedLinearRgb,
    "destination matrix should carry D50-XYZ to resolved-linear-RGB domain semantics");

  const auto snapshot = ocl::coloragent::captureParameterSnapshot(
    lowered,
    ocl::coloragent::defaultParameterBlock(lowered)
  );
  const std::array<double, 3> reference =
    ocl::coloragent::transformFloatRgb(plan, 0.8, 0.2, 0.4);
  const ocl::coloragent::ColorProgramExecutionResult result =
    ocl::coloragent::executeColorProgramD50LinearXyz(lowered, snapshot, { 0.8, 0.2, 0.4 });
  expect(result.ok(), "lowered ICC ColorProgram should execute through the ColorProgram runtime");
  expectClose(result.value.x, reference[0], 0.000001,
    "lowered ICC ColorProgram red should match TransformProgram execution");
  expectClose(result.value.y, reference[1], 0.000001,
    "lowered ICC ColorProgram green should match TransformProgram execution");
  expectClose(result.value.z, reference[2], 0.000001,
    "lowered ICC ColorProgram blue should match TransformProgram execution");

  ocl::coloragent::ColorProcessor processor;
  expect(ocl::coloragent::compileScalarColorProcessor(lowered, processor).ok(),
    "lowered ICC ColorProgram should compile as a ColorProcessor");
  auto contract = ocl::coloragent::defaultGeneratedCpuBackendContract();
  contract.compilerIdentity = "unit-test-color-local-target-proof";
  ocl::coloragent::GeneratedCpuSourcePackage package;
  expect(ocl::coloragent::generateColorProcessorCpuSourcePackage(
      processor,
      snapshot,
      contract,
      package
    ).ok(),
    "lowered ICC ColorProgram should produce a target source package");
  expect(package.compileTarget.valueProgramIdentity.rfind("cgv-", 0) == 0,
    "lowered ICC source package should bind a normalized ValueProgram identity");
  expect(package.compileTarget.resourceBufferCount == 0,
    "gamma/matrix ICC source package should not require sampled resource buffers");
  expect(package.compileTarget.schedulePlan.tileWidth == 0,
    "lowered ICC source package should not assign tile geometry");
  expect(package.source.find("ocl_phos_cpu_native_render_one") != std::string::npos,
    "lowered ICC source package should expose a colour-local callable body");
  expect(package.source.find("threadgroup") == std::string::npos &&
      package.source.find("[[buffer(") == std::string::npos,
    "ColorAgent target source should not assign Metal threadgroup or final binding indices");
}

void lowersSampledTrcTransformProgramToSymbolicColorProgramResources() {
  ocl::coloragent::ToneCurveInfo tableCurve;
  tableCurve.kind = ocl::coloragent::ToneCurveKind::table;
  tableCurve.tableEntryCount = 5;
  tableCurve.table = { 0.0, 4096.0 / 65535.0, 16384.0 / 65535.0, 40960.0 / 65535.0, 1.0 };

  ocl::coloragent::SourceProfile sourceProfile;
  sourceProfile.token = std::string(ocl::coloragent::kAdobeRgbProfile);

  ocl::coloragent::TransformOptions options;
  options.destination.profile = std::string(ocl::coloragent::kRec2020LinearProfile);
  options.destination.transferEncoding = ocl::coloragent::TransferEncoding::linear;
  const ocl::coloragent::ColorTransformPlan plan =
    ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, options);
  expect(plan.transformProgram != nullptr,
    "matrix/TRC ICC should compile a resolved TransformProgram for sampled-curve lowering proof");
  ocl::coloragent::TransformProgram sampledProgram = *plan.transformProgram;
  sampledProgram.identity = "test-sampled-trc-transform-program";
  sampledProgram.operations[0].curves[0] = tableCurve;
  sampledProgram.operations[0].curves[1] = tableCurve;
  sampledProgram.operations[0].curves[2] = tableCurve;

  ocl::coloragent::ColorProgram lowered;
  expect(ocl::coloragent::lowerTransformProgramToColorProgram(sampledProgram, lowered).ok(),
    "sampled-curve matrix/TRC TransformProgram should lower to a ColorProgram");
  expect(lowered.operations[0].transferCurves[0].kind == ocl::coloragent::ToneCurveKind::table,
    "sampled TransformProgram lowering should preserve table transfer curves");

  ocl::coloragent::ExecutionPolicy boundedPolicy;
  boundedPolicy.precision = ocl::coloragent::ExecutionPrecision::fast;
  boundedPolicy.conformance = ocl::coloragent::ExecutionConformance::bounded;
  ocl::coloragent::ColorProcessor processor;
  expect(ocl::coloragent::compileScalarColorProcessor(lowered, processor, boundedPolicy).ok(),
    "sampled TransformProgram ColorProgram should compile to a bounded physical processor");
  expect(processor.physicalProgram.resources.size() == 1,
    "sampled transfer tables should lower to one symbolic ColorProgram resource");

  ocl::coloragent::ColorProcessorResourcePlan resources;
  expect(ocl::coloragent::describeColorProcessorResources(processor, resources).ok(),
    "sampled TransformProgram processor should describe symbolic resources");
  expect(resources.descriptors.size() == 3,
    "sampled TransformProgram resources should include operation constants, parameters and sampled data");
  expect(resources.descriptors[2].kind == ocl::coloragent::ColorProcessorResourceKind::dataBuffer,
    "sampled transfer tables should export as a data-buffer resource descriptor");
  expect(resources.descriptors[2].name.find("transfer-table") != std::string::npos,
    "sampled data resource should preserve transfer-table provenance");
  expect(resources.descriptors[2].elementCount == 15,
    "sampled data resource should contain three five-sample transfer tables");

  const auto snapshot = ocl::coloragent::captureParameterSnapshot(
    lowered,
    ocl::coloragent::defaultParameterBlock(lowered)
  );
  std::vector<std::uint8_t> resourceExport;
  expect(ocl::coloragent::encodeColorProcessorResourceExportCbor(
      processor,
      snapshot,
      resourceExport
    ).ok(),
    "sampled resources should export through the symbolic resource envelope");
  const auto decoded = ocl::resource::decodeDeterministicCbor(resourceExport);
  const auto* schema = decoded.field("schema");
  expect(schema && schema->string == "opencolorlab.coloragent.resource-export.v1",
    "sampled resource export should use the shared ColorAgent resource schema");
  expect(decoded.field("gpu_executable_identity") == nullptr,
    "symbolic ColorProgram resource export should not assign a GPU executable identity");
}

void lowersMatrixTrcIccToMetalCallableColorFragment() {
  ocl::coloragent::SourceProfile sourceProfile;
  sourceProfile.token = std::string(ocl::coloragent::kAdobeRgbProfile);

  ocl::coloragent::TransformOptions options;
  options.destination.profile = std::string(ocl::coloragent::kSrgbLinearProfile);
  options.destination.transferEncoding = ocl::coloragent::TransferEncoding::linear;
  const ocl::coloragent::ColorTransformPlan plan =
    ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, options);
  expect(plan.transformProgram != nullptr,
    "matrix/TRC ICC fragment proof should compile a resolved TransformProgram");

  ocl::coloragent::ColorProgram lowered;
  expect(ocl::coloragent::lowerTransformProgramToColorProgram(*plan.transformProgram, lowered).ok(),
    "matrix/TRC ICC fragment proof should lower to a ColorProgram");

  ocl::coloragent::ColorProcessor processor;
  expect(ocl::coloragent::compileScalarColorProcessor(lowered, processor).ok(),
    "matrix/TRC ICC fragment proof should compile a ColorProcessor");

  ocl::coloragent::CallableColorFragment fragment;
  const ocl::coloragent::CallableColorFragmentTargetContract contract =
    ocl::coloragent::defaultMetalCallableColorFragmentTargetContract();
  expect(ocl::coloragent::generateCallableColorFragment(processor, contract, fragment).ok(),
    "matrix/TRC ICC should lower to a Metal CallableColorFragment");
  expect(fragment.schema == "opencolorlab.coloragent.callable-fragment.v0",
    "callable fragment should use the embedding schema");
  expect(fragment.identity.rfind("cff-", 0) == 0,
    "callable fragment should carry a stable fragment identity");
  expect(fragment.targetContract.target == ocl::coloragent::CallableColorFragmentTargetKind::metal,
    "callable fragment should record the Metal target contract");
  expect(fragment.inputDomain == ocl::coloragent::ColorProgramDomain::resolvedEncodedRgb,
    "matrix/TRC callable fragment should expose its characterized input domain");
  expect(fragment.outputDomain == ocl::coloragent::ColorProgramDomain::resolvedLinearRgb,
    "matrix/TRC callable fragment should expose its characterized output domain");
  expect(fragment.inputValueKind == ocl::coloragent::ColorProgramValueKind::colorTriplet &&
      fragment.outputValueKind == ocl::coloragent::ColorProgramValueKind::colorTriplet,
    "callable fragment should expose a colour-triplet value ABI");
  expect(fragment.resources.empty(),
    "matrix/TRC callable fragment should not require symbolic sampled resources");
  expect(fragment.parameterBlock.parameterCount == 0,
    "matrix/TRC callable fragment should not carry live parameter values");
  expect(fragment.parameterBlock.byteLength == sizeof(std::uint32_t) &&
      fragment.parameterBlock.alignment == alignof(std::uint32_t),
    "matrix/TRC callable fragment should describe the fixed empty parameter block ABI");
  expect(fragment.runtimeContext.byteLength == sizeof(std::uint32_t) &&
      fragment.runtimeContext.alignment == alignof(std::uint32_t),
    "initial callable fragment context should describe the fixed empty context block ABI");
  expect(fragment.source.find("float3 " + fragment.callableSymbol + "(float3 input") != std::string::npos,
    "Metal callable fragment should expose a colour-local float3 entry point");
  expect(fragment.source.find("[[buffer(") == std::string::npos &&
      fragment.source.find("threadgroup") == std::string::npos &&
      fragment.source.find("kernel ") == std::string::npos,
    "Metal callable fragment should not assign final bindings, threadgroups or dispatch entry points");
  expect(fragment.source.find("ocl_phos_cpu_native_render") == std::string::npos,
    "callable fragment should not reuse the standalone CPU render entry point");

  const auto artifact = ocl::coloragent::compileCallableTargetArtifact(
    lowered,
    contract,
    "phc-test-matrix-trc"
  );
  expect(artifact.ok(), "ColorAgent should own matrix/TRC callable target artifact compilation");
  expect(artifact.artifact.schema == "opencolorlab.coloragent.callable-target-artifact.v0",
    "callable target artifact should expose the ColorAgent artifact schema");
  expect(artifact.artifact.identity.rfind("cfa-", 0) == 0,
    "callable target artifact should have a ColorAgent artifact identity");
  expect(artifact.artifact.sourceComputationIdentity == "phc-test-matrix-trc",
    "callable target artifact should retain the supplied computation identity");
  expect(artifact.artifact.fragment.schema == "opencolorlab.coloragent.callable-fragment.v0",
    "callable target artifact should carry a generated callable fragment");
  expect(artifact.artifact.targetContractIdentity == artifact.artifact.fragment.targetContractIdentity,
    "callable target artifact should retain the fragment target contract identity");

  ocl::coloragent::CallableColorFragment repeated;
  expect(ocl::coloragent::generateCallableColorFragment(processor, contract, repeated).ok(),
    "callable fragment generation should be reproducible");
  expect(repeated.identity == fragment.identity &&
      repeated.sourceIdentity == fragment.sourceIdentity &&
      repeated.callableSymbol == fragment.callableSymbol,
    "callable fragment identity, source identity and symbol should be stable");

  ocl::coloragent::CallableColorFragmentTargetContract incompleteContract = contract;
  incompleteContract.sourceAbi.clear();
  ocl::coloragent::CallableColorFragment rejected;
  const ocl::coloragent::CallableColorFragmentGenerationResult rejectedStatus =
    ocl::coloragent::generateCallableColorFragment(processor, incompleteContract, rejected);
  expect(rejectedStatus.status == ocl::coloragent::CallableColorFragmentGenerationStatus::unsupportedTarget,
    "C++ callable fragment generation should expose unsupported target/capability separately");
}

void lowersRgbLutIccTransformProgramToColorProgram() {
  const std::vector<std::uint8_t> profileBytes = rgbA2BIcc(identityMft2A2BTag());
  ocl::coloragent::SourceProfile sourceProfile;
  sourceProfile.iccProfile = profileBytes;

  ocl::coloragent::TransformOptions options;
  options.destination.profile = std::string(ocl::coloragent::kSrgbLinearProfile);
  options.destination.transferEncoding = ocl::coloragent::TransferEncoding::linear;
  const ocl::coloragent::ColorTransformPlan plan =
    ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, options);
  if (!plan.transformAvailable) {
    throw std::runtime_error(
      std::string("RGB LUT ICC should compile to an executable TransformProgram: ") + plan.reason
    );
  }
  expect(plan.transformProgram != nullptr, "RGB LUT ICC should expose a TransformProgram");
  expect(plan.transformProgram->kind == ocl::coloragent::TransformProgramKind::lutRgb,
    "RGB LUT ICC should compile through the LUT RGB TransformProgram path");
  expect(plan.transformProgram->operations.size() >= 5,
    "RGB LUT ICC TransformProgram should expose explicit staged operations");
  expect(plan.transformProgram->operations[0].stageRole ==
      ocl::coloragent::TransformProgramStageRole::iccAtoBInputCurves,
    "RGB LUT ICC TransformProgram should identify AToB input curves by stage role");
  expect(std::any_of(
      plan.transformProgram->operations.begin(),
      plan.transformProgram->operations.end(),
      [](const ocl::coloragent::TransformProgramOperation& operation) {
        return operation.stageRole == ocl::coloragent::TransformProgramStageRole::iccAtoBClut;
      }
    ),
    "RGB LUT ICC TransformProgram should identify the AToB CLUT by stage role");

  ocl::coloragent::ColorProgram lowered;
  expect(ocl::coloragent::lowerTransformProgramToColorProgram(*plan.transformProgram, lowered).ok(),
    "RGB LUT TransformProgram should lower to a ColorProgram");
  expect(lowered.inputDomain == ocl::coloragent::ColorProgramDomain::resolvedEncodedRgb,
    "lowered RGB LUT ColorProgram should consume resolved encoded RGB values");
  expect(lowered.outputDomain == ocl::coloragent::ColorProgramDomain::resolvedLinearRgb,
    "linear RGB LUT destination should produce resolved linear RGB values");

  const auto clutOperation = std::find_if(
    lowered.operations.begin(),
    lowered.operations.end(),
    [](const ocl::coloragent::ColorProgramOperation& operation) {
      return operation.kind == ocl::coloragent::ColorProgramOperationKind::clut3dTriplet;
    }
  );
  expect(clutOperation != lowered.operations.end(),
    "lowered RGB LUT ColorProgram should contain a 3D CLUT operation");
  expect(clutOperation->inputDomain == ocl::coloragent::ColorProgramDomain::profileNormalizedTriplet &&
      clutOperation->outputDomain == ocl::coloragent::ColorProgramDomain::profilePcsTriplet,
    "RGB LUT CLUT should remain in profile-local triplet domains rather than claiming RGB or PCS meaning");
  expect(std::none_of(
      lowered.operations.begin(),
      lowered.operations.end(),
      [](const ocl::coloragent::ColorProgramOperation& operation) {
        return operation.semanticPhase.rfind("source-lut", 0) == 0 &&
          (operation.inputDomain == ocl::coloragent::ColorProgramDomain::resolvedLinearRgb ||
           operation.outputDomain == ocl::coloragent::ColorProgramDomain::resolvedLinearRgb);
      }
    ),
    "profile-local ICC LUT operations should not acquire resolved-linear-RGB semantics");
  expect(clutOperation->clut3d.gridPoints[0] == 3 &&
      clutOperation->clut3d.gridPoints[1] == 3 &&
      clutOperation->clut3d.gridPoints[2] == 3,
    "lowered RGB LUT ColorProgram should preserve the ICC CLUT grid shape");
  expect(clutOperation->clut3d.interpolation == ocl::coloragent::ColorProgramInterpolation::linear,
    "mft2 ICC LUT lowering should preserve linear interpolation policy");

  const auto snapshot = ocl::coloragent::captureParameterSnapshot(
    lowered,
    ocl::coloragent::defaultParameterBlock(lowered)
  );
  const std::array<ocl::coloragent::RgbF64, 4> inputs{ {
    { 0.0, 0.0, 0.0 },
    { 0.25, 0.5, 0.75 },
    { 0.6, 0.3, 0.2 },
    { 1.0, 0.25, 0.75 }
  } };
  for (const ocl::coloragent::RgbF64& input : inputs) {
    const std::array<double, 3> reference =
      ocl::coloragent::transformFloatRgb(plan, input.r, input.g, input.b);
    const ocl::coloragent::ColorProgramExecutionResult result =
      ocl::coloragent::executeColorProgramD50LinearXyz(lowered, snapshot, {
        input.r,
        input.g,
        input.b
      });
    expect(result.ok(), "lowered RGB LUT ColorProgram should execute");
    expectClose(result.value.x, reference[0], 0.00001,
      "lowered RGB LUT ColorProgram red should match TransformProgram execution");
    expectClose(result.value.y, reference[1], 0.00001,
      "lowered RGB LUT ColorProgram green should match TransformProgram execution");
    expectClose(result.value.z, reference[2], 0.00001,
      "lowered RGB LUT ColorProgram blue should match TransformProgram execution");
  }

  ocl::coloragent::ExecutionPolicy boundedPolicy;
  boundedPolicy.precision = ocl::coloragent::ExecutionPrecision::fast;
  boundedPolicy.conformance = ocl::coloragent::ExecutionConformance::bounded;
  ocl::coloragent::ColorProcessor processor;
  expect(ocl::coloragent::compileScalarColorProcessor(lowered, processor, boundedPolicy).ok(),
    "lowered RGB LUT ColorProgram should compile as a bounded ColorProcessor");

  ocl::coloragent::ColorProcessorResourcePlan resources;
  expect(ocl::coloragent::describeColorProcessorResources(processor, resources).ok(),
    "lowered RGB LUT ColorProcessor should describe symbolic resources");
  const auto clutResource = std::find_if(
    resources.descriptors.begin(),
    resources.descriptors.end(),
    [](const ocl::coloragent::ColorProcessorResourceDescriptor& descriptor) {
      return descriptor.kind == ocl::coloragent::ColorProcessorResourceKind::dataBuffer &&
        descriptor.name.find("source-rgb-a2b-clut.clut3d") != std::string::npos;
    }
  );
  expect(clutResource != resources.descriptors.end(),
    "lowered RGB LUT ColorProgram should expose the CLUT as a symbolic data resource");
  expect(clutResource->elementCount == 3 * 3 * 3 * 3,
    "lowered RGB LUT symbolic CLUT resource should contain one triplet per grid point");

  std::vector<std::uint8_t> resourceExport;
  expect(ocl::coloragent::encodeColorProcessorResourceExportCbor(
      processor,
      snapshot,
      resourceExport
    ).ok(),
    "lowered RGB LUT resources should export through the symbolic ColorAgent envelope");
  const auto decoded = ocl::resource::decodeDeterministicCbor(resourceExport);
  expect(decoded.field("gpu_executable_identity") == nullptr,
    "lowered RGB LUT resource export should not assign a GPU executable identity");
}

void lowersRgbLutIccToMetalCallableColorFragment() {
  const std::vector<std::uint8_t> profileBytes = rgbA2BIcc(identityMft2A2BTag());
  ocl::coloragent::SourceProfile sourceProfile;
  sourceProfile.iccProfile = profileBytes;

  ocl::coloragent::TransformOptions options;
  options.destination.profile = std::string(ocl::coloragent::kSrgbLinearProfile);
  options.destination.transferEncoding = ocl::coloragent::TransferEncoding::linear;
  const ocl::coloragent::ColorTransformPlan plan =
    ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, options);
  expect(plan.transformProgram != nullptr &&
      plan.transformProgram->kind == ocl::coloragent::TransformProgramKind::lutRgb,
    "RGB LUT ICC fragment proof should compile through the LUT RGB TransformProgram path");

  ocl::coloragent::ColorProgram lowered;
  expect(ocl::coloragent::lowerTransformProgramToColorProgram(*plan.transformProgram, lowered).ok(),
    "RGB LUT ICC fragment proof should lower to a ColorProgram");
  ocl::coloragent::ExecutionPolicy boundedPolicy;
  boundedPolicy.precision = ocl::coloragent::ExecutionPrecision::fast;
  boundedPolicy.conformance = ocl::coloragent::ExecutionConformance::bounded;
  ocl::coloragent::ColorProcessor processor;
  expect(ocl::coloragent::compileScalarColorProcessor(lowered, processor, boundedPolicy).ok(),
    "RGB LUT ICC fragment proof should compile a bounded ColorProcessor");

  ocl::coloragent::CallableColorFragment fragment;
  expect(ocl::coloragent::generateCallableColorFragment(
      processor,
      ocl::coloragent::defaultMetalCallableColorFragmentTargetContract(),
      fragment
    ).ok(),
    "RGB LUT ICC should lower to a Metal CallableColorFragment");
  expect(fragment.resources.size() >= 1,
    "RGB LUT callable fragment should describe symbolic sampled resources");
  expect(fragment.parameterBlock.byteLength == sizeof(std::uint32_t) &&
      fragment.parameterBlock.alignment == alignof(std::uint32_t) &&
      fragment.runtimeContext.byteLength == sizeof(std::uint32_t) &&
      fragment.runtimeContext.alignment == alignof(std::uint32_t),
    "RGB LUT callable fragment should describe constructible fixed parameter/context blocks");
  const auto clutResource = std::find_if(
    fragment.resources.begin(),
    fragment.resources.end(),
    [](const ocl::coloragent::CallableColorFragmentResourceDescriptor& descriptor) {
      return descriptor.elementCount == 3 * 3 * 3 * 3 &&
        descriptor.byteLength == 3 * 3 * 3 * 3 * sizeof(float);
    }
  );
  expect(clutResource != fragment.resources.end(),
    "RGB LUT callable fragment should expose the 3D CLUT as a symbolic local resource");
  expect(std::find(
      fragment.requiredTargetCapabilities.begin(),
      fragment.requiredTargetCapabilities.end(),
      "coloragent.clut3d-triplet"
    ) != fragment.requiredTargetCapabilities.end(),
    "RGB LUT callable fragment should declare its CLUT target capability");
  expect(fragment.source.find("constant float* " + clutResource->localName) != std::string::npos,
    "Metal callable fragment should reference CLUT data through a symbolic local resource argument");
  expect(fragment.source.find("ocl_ca_clut3d_linear") != std::string::npos,
    "Metal callable fragment should include explicit CLUT interpolation logic");
  expect(fragment.source.find("[[buffer(") == std::string::npos &&
      fragment.source.find("threadgroup") == std::string::npos &&
      fragment.source.find("kernel ") == std::string::npos,
    "RGB LUT Metal callable fragment should not assign final bindings, threadgroups or dispatch entry points");

  const auto artifact = ocl::coloragent::compileCallableTargetArtifact(
    lowered,
    ocl::coloragent::defaultMetalCallableColorFragmentTargetContract(),
    "phc-test-rgb-lut"
  );
  expect(artifact.ok(), "ColorAgent should own RGB LUT callable target artifact compilation");
  expect(artifact.artifact.schema == "opencolorlab.coloragent.callable-target-artifact.v0",
    "RGB LUT callable target artifact should expose the ColorAgent artifact schema");
  expect(artifact.artifact.sourceComputationIdentity == "phc-test-rgb-lut",
    "RGB LUT callable target artifact should retain the supplied computation identity");
  expect(artifact.artifact.fragment.resources.size() == fragment.resources.size(),
    "RGB LUT callable target artifact should retain symbolic resource descriptors");
}

void transformProgramReferenceFixtureMatchesRuntime() {
  const std::filesystem::path profileDir = OCL_COLORAGENT_PROFILE_DIR;
  const std::string fixture = readTextFile(profileDir.parent_path() / "fixtures" / "transform-program-reference-v0.json");
  const std::array<std::string_view, 12> expectedFixtureNames{ {
    "srgb-icc-to-rec2020-linear-rgb-f64",
    "srgb-icc-to-srgb-encoded-rgb-u8",
    "srgb-icc-to-rec2020-linear-rgb-f64-ramp",
    "srgb-icc-to-rec2020-linear-rgb-f64-near-black",
    "srgb-icc-to-rec2020-linear-rgb-f64-odd-padded-grid",
    "srgb-icc-to-srgb-encoded-rgb-u8-row-stride",
    "srgb-icc-to-srgb-encoded-rgb-u8-near-black",
    "srgb-icc-to-srgb-encoded-rgb-u8-odd-padded-grid",
    "srgb-icc-to-rec2020-linear-rgb-f64-clipped-endpoint-grid",
    "srgb-icc-to-srgb-encoded-rgb-u8-clipped-endpoint-grid",
    "srgb-icc-to-rec2020-linear-rgb-f64-odd-checker-grid",
    "srgb-icc-to-srgb-encoded-rgb-u8-odd-checker-grid"
  } };
  for (std::string_view name : expectedFixtureNames) {
    expect(fixture.find("\"name\": " + jsonString(name)) != std::string::npos,
      "reference fixture should include the expanded fixture corpus");
  }
  const std::vector<std::uint8_t> srgb = readBinaryFile((profileDir / "srgb.icc").string());
  ocl::coloragent::SourceProfile sourceProfile;
  sourceProfile.iccProfile = srgb;
  const std::array<std::uint8_t, 6> sourceBytes{ 255, 0, 0, 0, 255, 0 };

  ocl::coloragent::BufferView sourceView;
  sourceView.data = const_cast<std::uint8_t*>(sourceBytes.data());
  sourceView.byteLength = sourceBytes.size();
  sourceView.pixelStride = 3;
  sourceView.rowStride = 6;
  sourceView.width = 2;
  sourceView.height = 1;
  sourceView.format.width = 2;
  sourceView.format.height = 1;
  sourceView.format.bitDepth = 8;
  sourceView.format.sampleStorage = ocl::coloragent::SampleStorage::u8;
  sourceView.format.channelLayout = ocl::coloragent::ChannelLayout::rgb;

  ocl::coloragent::TransformOptions rec2020Options;
  rec2020Options.destination.profile = std::string(ocl::coloragent::kRec2020LinearProfile);
  rec2020Options.destination.transferEncoding = ocl::coloragent::TransferEncoding::linear;
  rec2020Options.destination.channelLayout = ocl::coloragent::ChannelLayout::rgb;
  rec2020Options.destination.sampleStorage = ocl::coloragent::SampleStorage::f64;
  rec2020Options.renderingIntent = ocl::coloragent::RenderingIntent::relativeColorimetric;
  rec2020Options.blackPointCompensation = false;
  const ocl::coloragent::ColorTransformPlan rec2020 =
    ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, rec2020Options);
  expect(rec2020.transformProgram != nullptr, "reference fixture Rec.2020 transform should compile");
  expect(fixture.find("\"transform_program_identity\": " + jsonString(rec2020.transformProgram->identity)) != std::string::npos,
    "reference fixture should pin Rec.2020 TransformProgram identity");
  expect(fixture.find("\"serialized_program\": " + jsonString(rec2020.transformProgram->serialized)) != std::string::npos,
    "reference fixture should pin Rec.2020 serialized TransformProgram");
  expect(fixture.find("\"operations\": [") != std::string::npos,
    "reference fixture should include canonical structured TransformProgram operations");
  expect(fixture.find("\"kind\": \"input-transfer-curves\"") != std::string::npos,
    "reference fixture should include structured input curve operation");
  expect(fixture.find("\"kind\": \"pcs-d50-to-destination-matrix\"") != std::string::npos,
    "reference fixture should include structured destination matrix operation");

  std::array<double, 6> rec2020Output{};
  ocl::coloragent::BufferView rec2020Destination;
  rec2020Destination.data = rec2020Output.data();
  rec2020Destination.byteLength = rec2020Output.size() * sizeof(double);
  rec2020Destination.pixelStride = 3 * sizeof(double);
  rec2020Destination.rowStride = 6 * sizeof(double);
  rec2020Destination.width = 2;
  rec2020Destination.height = 1;
  rec2020Destination.format.width = 2;
  rec2020Destination.format.height = 1;
  rec2020Destination.format.bitDepth = 64;
  rec2020Destination.format.sampleStorage = ocl::coloragent::SampleStorage::f64;
  rec2020Destination.format.channelLayout = ocl::coloragent::ChannelLayout::rgb;
  const ocl::coloragent::ExecutionResult rec2020Result =
    ocl::coloragent::executeTransformProgram(*rec2020.transformProgram, sourceView, rec2020Destination);
  expect(rec2020Result.ok(), "reference fixture Rec.2020 TransformProgram should execute");
  const std::array<double, 6> rec2020Reference{ 0.62751, 0.0691008, 0.0163869, 0.329296, 0.919503, 0.0880061 };
  for (std::size_t index = 0; index < rec2020Reference.size(); ++index) {
    expectClose(rec2020Output[index], rec2020Reference[index], 0.00001,
      "reference fixture Rec.2020 output should match scalar execution");
  }

  ocl::coloragent::TransformOptions srgbOptions;
  srgbOptions.destination.profile = std::string(ocl::coloragent::kSrgbProfile);
  srgbOptions.destination.transferEncoding = ocl::coloragent::TransferEncoding::profileEncoded;
  srgbOptions.destination.channelLayout = ocl::coloragent::ChannelLayout::rgb;
  srgbOptions.destination.sampleStorage = ocl::coloragent::SampleStorage::u8;
  srgbOptions.renderingIntent = ocl::coloragent::RenderingIntent::relativeColorimetric;
  srgbOptions.blackPointCompensation = false;
  const ocl::coloragent::ColorTransformPlan srgbOutput =
    ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, srgbOptions);
  expect(srgbOutput.transformProgram != nullptr, "reference fixture sRGB RGB transform should compile");
  expect(fixture.find("\"transform_program_identity\": " + jsonString(srgbOutput.transformProgram->identity)) != std::string::npos,
    "reference fixture should pin sRGB RGB TransformProgram identity");
  expect(fixture.find("\"serialized_program\": " + jsonString(srgbOutput.transformProgram->serialized)) != std::string::npos,
    "reference fixture should pin sRGB RGB serialized TransformProgram");
  expect(fixture.find("\"kind\": \"destination-to-display-srgb-matrix\"") == std::string::npos,
    "reference fixture should not include the removed destination-to-display operation");
  expect(fixture.find("\"transfer_function\": \"srgb-iec61966-2-1\"") != std::string::npos,
    "reference fixture should include structured output transfer function");

  std::array<std::uint8_t, 6> rgbOutput{};
  ocl::coloragent::BufferView rgbDestination;
  rgbDestination.data = rgbOutput.data();
  rgbDestination.byteLength = rgbOutput.size();
  rgbDestination.pixelStride = 3;
  rgbDestination.rowStride = 6;
  rgbDestination.width = 2;
  rgbDestination.height = 1;
  rgbDestination.format.width = 2;
  rgbDestination.format.height = 1;
  rgbDestination.format.bitDepth = 8;
  rgbDestination.format.sampleStorage = ocl::coloragent::SampleStorage::u8;
  rgbDestination.format.channelLayout = ocl::coloragent::ChannelLayout::rgb;
  const ocl::coloragent::ExecutionResult rgbResult =
    ocl::coloragent::executeTransformProgram(*srgbOutput.transformProgram, sourceView, rgbDestination);
  expect(rgbResult.ok(), "reference fixture sRGB RGB TransformProgram should execute");
  expect(rgbOutput == std::array<std::uint8_t, 6>{ 255, 0, 0, 0, 255, 0 },
    "reference fixture sRGB RGB output should match scalar execution");

	  struct ProfileEncodedOutputCase {
	    std::string_view token;
	    std::string_view transferFunction;
	    std::uint8_t firstRedMinimum;
	    std::uint8_t greenRedMaximum;
	  };
	  const std::array<ProfileEncodedOutputCase, 4> profileEncodedCases{ {
	    { ocl::coloragent::kSrgbProfile, "srgb-iec61966-2-1", 250, 16 },
	    { ocl::coloragent::kDisplayP3Profile, "srgb-iec61966-2-1", 230, 128 },
	    { ocl::coloragent::kAdobeRgbProfile, "gamma:value=2.199218750", 215, 160 },
	    { ocl::coloragent::kDciP3Profile, "gamma:value=2.601562500", 220, 128 }
	  } };
  for (const ProfileEncodedOutputCase& outputCase : profileEncodedCases) {
    ocl::coloragent::TransformOptions caseOptions = srgbOptions;
    caseOptions.destination.profile = std::string(outputCase.token);
    const ocl::coloragent::ColorTransformPlan casePlan =
      ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, caseOptions);
    expect(casePlan.transformAvailable && casePlan.transformProgram != nullptr,
      "named RGB output profile should compile to bounded ColorAgent execution");
    if (outputCase.token == ocl::coloragent::kSrgbProfile) {
      expect(std::holds_alternative<ocl::coloragent::NamedColorSpace>(casePlan.encodedColour),
        "sRGB output should carry named ColorSpace");
    } else {
      expect(std::holds_alternative<ocl::coloragent::IccColorSpace>(casePlan.encodedColour),
        "non-NCLX RGB output profiles should carry exact ICC ColorSpace");
    }
    expect(casePlan.transformProgram->operations.back().transferFunction == outputCase.transferFunction,
      "named RGB output profile should expose its own output transfer function");
    std::array<std::uint8_t, 6> caseOutput{};
    ocl::coloragent::BufferView caseDestination = rgbDestination;
    caseDestination.data = caseOutput.data();
    caseDestination.byteLength = caseOutput.size();
    const ocl::coloragent::ExecutionResult caseResult =
      ocl::coloragent::executeTransformProgram(*casePlan.transformProgram, sourceView, caseDestination);
    expect(caseResult.ok(), "named RGB profile-encoded TransformProgram should execute over bounded rows");
	    expect(caseOutput[0] >= outputCase.firstRedMinimum &&
	        caseOutput[3] <= outputCase.greenRedMaximum,
	      "named RGB profile-encoded TransformProgram should produce plausible converted RGB samples");
	  }

  ocl::coloragent::TransformOptions rgbaOptions = srgbOptions;
  rgbaOptions.destination.channelLayout = ocl::coloragent::ChannelLayout::rgba;
  const ocl::coloragent::ColorTransformPlan rgbaPlan =
    ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, rgbaOptions);
  expect(rgbaPlan.transformProgram != nullptr, "profile-encoded RGBA transform should compile");
  const std::array<std::uint8_t, 8> rgbaSourceBytes{ 255, 0, 0, 17, 0, 255, 0, 128 };
  ocl::coloragent::BufferView rgbaSourceView = sourceView;
  rgbaSourceView.data = const_cast<std::uint8_t*>(rgbaSourceBytes.data());
  rgbaSourceView.byteLength = rgbaSourceBytes.size();
  rgbaSourceView.pixelStride = 4;
  rgbaSourceView.rowStride = 8;
  rgbaSourceView.format.channelLayout = ocl::coloragent::ChannelLayout::rgba;
  std::array<std::uint8_t, 8> rgbaOutput{};
  ocl::coloragent::BufferView rgbaDestination = rgbDestination;
  rgbaDestination.data = rgbaOutput.data();
  rgbaDestination.byteLength = rgbaOutput.size();
  rgbaDestination.pixelStride = 4;
  rgbaDestination.rowStride = 8;
  rgbaDestination.format.channelLayout = ocl::coloragent::ChannelLayout::rgba;
  const ocl::coloragent::TransformSupport rgbaSupport =
    ocl::coloragent::validateTransformBuffers(*rgbaPlan.transformProgram, rgbaSourceView, rgbaDestination);
  expect(rgbaSupport.supported, "validateTransformBuffers should accept RGBA-to-RGBA alpha-copy execution");
  const ocl::coloragent::ExecutionResult rgbaResult =
    ocl::coloragent::executeTransformProgram(*rgbaPlan.transformProgram, rgbaSourceView, rgbaDestination);
  expect(rgbaResult.ok(), "profile-encoded RGBA TransformProgram should execute");
  expect(rgbaOutput == std::array<std::uint8_t, 8>{ 255, 0, 0, 17, 0, 255, 0, 128 },
    "profile-encoded RGBA output should copy alpha unchanged");

  const ocl::coloragent::TransformSupport addAlphaSupport =
    ocl::coloragent::validateTransformBuffers(*rgbaPlan.transformProgram, sourceView, rgbaDestination);
  expect(!addAlphaSupport.supported &&
      addAlphaSupport.dimension == ocl::coloragent::TransformSupportDimension::channelLayout,
    "validateTransformBuffers should reject RGB-to-RGBA alpha addition");

  ocl::coloragent::TransformOptions srgbU16Options = srgbOptions;
  srgbU16Options.destination.channelLayout = ocl::coloragent::ChannelLayout::rgb;
  srgbU16Options.destination.sampleStorage = ocl::coloragent::SampleStorage::u16le;
  const ocl::coloragent::ColorTransformPlan srgbU16Output =
    ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, srgbU16Options);
  expect(srgbU16Output.transformProgram != nullptr, "profile-encoded RGB u16 transform should compile");
  std::array<std::uint8_t, 12> rgbU16Output{};
  ocl::coloragent::BufferView rgbU16Destination = rgbDestination;
  rgbU16Destination.data = rgbU16Output.data();
  rgbU16Destination.byteLength = rgbU16Output.size();
  rgbU16Destination.pixelStride = 6;
  rgbU16Destination.rowStride = 12;
  rgbU16Destination.format.bitDepth = 16;
  rgbU16Destination.format.sampleStorage = ocl::coloragent::SampleStorage::u16le;
  const ocl::coloragent::ExecutionResult rgbU16Result =
    ocl::coloragent::executeTransformProgram(*srgbU16Output.transformProgram, sourceView, rgbU16Destination);
  expect(rgbU16Result.ok(), "profile-encoded RGB u16 TransformProgram should execute");
  expect(rgbU16Output == std::array<std::uint8_t, 12>{ 0xff, 0xff, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 0, 0 },
    "profile-encoded RGB u16 output should use destination profile encoding");

  ocl::coloragent::TransformOptions linearRgbaOptions = rec2020Options;
  linearRgbaOptions.destination.channelLayout = ocl::coloragent::ChannelLayout::rgba;
  linearRgbaOptions.destination.sampleStorage = ocl::coloragent::SampleStorage::f32;
  const ocl::coloragent::ColorTransformPlan linearRgbaOutput =
    ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, linearRgbaOptions);
  expect(linearRgbaOutput.transformProgram != nullptr, "linear RGBA f32 transform should compile");
  std::array<float, 8> linearRgbaBytes{};
  ocl::coloragent::BufferView linearRgbaDestination = rgbaSourceView;
  linearRgbaDestination.data = linearRgbaBytes.data();
  linearRgbaDestination.byteLength = linearRgbaBytes.size() * sizeof(float);
  linearRgbaDestination.pixelStride = 4 * sizeof(float);
  linearRgbaDestination.rowStride = 8 * sizeof(float);
  linearRgbaDestination.format.bitDepth = 32;
  linearRgbaDestination.format.sampleStorage = ocl::coloragent::SampleStorage::f32;
  const ocl::coloragent::ExecutionResult linearRgbaResult =
    ocl::coloragent::executeTransformProgram(*linearRgbaOutput.transformProgram, rgbaSourceView, linearRgbaDestination);
  expect(linearRgbaResult.ok(), "linear RGBA f32 TransformProgram should execute");
  expectClose(linearRgbaBytes[3], 17.0 / 255.0, 0.000001, "linear RGBA f32 should copy first alpha");
  expectClose(linearRgbaBytes[7], 128.0 / 255.0, 0.000001, "linear RGBA f32 should copy second alpha");
}

void executesBoundedCmykDestinationProfile() {
  ocl::coloragent::SourceProfile sourceProfile;
  sourceProfile.token = std::string(ocl::coloragent::kSrgbProfile);

  ocl::coloragent::TransformOptions options;
  options.destination.profile = std::string(ocl::coloragent::kUsWebCoatedSwopProfile);
  options.destination.transferEncoding = ocl::coloragent::TransferEncoding::profileEncoded;
  options.destination.channelLayout = ocl::coloragent::ChannelLayout::cmyk;
  options.destination.sampleStorage = ocl::coloragent::SampleStorage::u8;

  const ocl::coloragent::ColorTransformPlan plan =
    ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, options);
  expect(plan.sourceProfileRecognized, "sRGB source should be recognized for CMYK output");
  expect(plan.transformAvailable && plan.transformProgram != nullptr,
    "sRGB to SWOP CMYK should compile to a bounded ColorAgent TransformProgram");
  expect(plan.transformProgram->kind == ocl::coloragent::TransformProgramKind::lutPcsToDevice,
    "CMYK output should compile as a PCS-to-device LUT program");
  expect(plan.transformProgram->destination.channelLayout == ocl::coloragent::ChannelLayout::cmyk,
    "CMYK output program should retain the CMYK destination layout");
  expect(plan.transformProgram->operations[2].kind == ocl::coloragent::TransformProgramOperationKind::pcsD50XyzToLab,
    "CMYK output program should convert D50 XYZ to Lab before B2A execution");
  expect(plan.transformProgram->operations[2].inputChannelLayout == ocl::coloragent::ChannelLayout::xyz &&
      plan.transformProgram->operations[2].outputChannelLayout == ocl::coloragent::ChannelLayout::lab,
    "CMYK output program should describe explicit PCS XYZ to Lab stage contract");
  expect(plan.transformProgram->operations[4].inputChannelLayout == ocl::coloragent::ChannelLayout::lab &&
      plan.transformProgram->operations[4].outputChannelLayout == ocl::coloragent::ChannelLayout::cmyk,
    "CMYK output program should describe explicit Lab-to-CMYK CLUT stage contract");
  expect(plan.transformProgram->operations[4].clut.outputChannels == 4,
    "CMYK output program should expose a four-channel destination CLUT");
  const auto* encodedIcc = std::get_if<ocl::coloragent::IccColorSpace>(&plan.encodedColour);
  expect(encodedIcc != nullptr,
    "CMYK destination should carry exact ICC ColorSpace");
  expect(encodedIcc && encodedIcc->profile.dataColourSpace == ocl::coloragent::IccDataColourSpace::cmyk,
    "CMYK destination color space should retain the CMYK data colour space");

  const std::array<std::uint8_t, 6> sourceBytes{ 255, 255, 255, 0, 0, 0 };
  ocl::coloragent::BufferView sourceView;
  sourceView.data = const_cast<std::uint8_t*>(sourceBytes.data());
  sourceView.byteLength = sourceBytes.size();
  sourceView.pixelStride = 3;
  sourceView.rowStride = 6;
  sourceView.width = 2;
  sourceView.height = 1;
  sourceView.format.width = 2;
  sourceView.format.height = 1;
  sourceView.format.bitDepth = 8;
  sourceView.format.sampleStorage = ocl::coloragent::SampleStorage::u8;
  sourceView.format.channelLayout = ocl::coloragent::ChannelLayout::rgb;

  std::array<std::uint8_t, 8> cmykOutput{};
  ocl::coloragent::BufferView destination;
  destination.data = cmykOutput.data();
  destination.byteLength = cmykOutput.size();
  destination.pixelStride = 4;
  destination.rowStride = 8;
  destination.width = 2;
  destination.height = 1;
  destination.format.width = 2;
  destination.format.height = 1;
  destination.format.bitDepth = 8;
  destination.format.sampleStorage = ocl::coloragent::SampleStorage::u8;
  destination.format.channelLayout = ocl::coloragent::ChannelLayout::cmyk;

  const ocl::coloragent::TransformSupport support =
    ocl::coloragent::validateTransformBuffers(*plan.transformProgram, sourceView, destination);
  expect(support.supported, "validateTransformBuffers should accept bounded RGB-to-CMYK rows");
  const ocl::coloragent::ExecutionResult result =
    ocl::coloragent::executeTransformProgram(*plan.transformProgram, sourceView, destination);
  expect(result.ok(), "bounded RGB-to-CMYK TransformProgram should execute");
  expect(cmykOutput[3] < cmykOutput[7],
    "white should require less black ink than black through the SWOP destination profile");
  expect(cmykOutput[4] > cmykOutput[0] &&
      cmykOutput[5] > cmykOutput[1] &&
      cmykOutput[6] > cmykOutput[2],
    "black should produce visibly different CMY values from white through the SWOP profile");

  ocl::coloragent::BufferView badDestination = destination;
  badDestination.format.channelLayout = ocl::coloragent::ChannelLayout::rgb;
  const ocl::coloragent::TransformSupport badSupport =
    ocl::coloragent::validateTransformBuffers(*plan.transformProgram, sourceView, badDestination);
  expect(!badSupport.supported &&
      badSupport.dimension == ocl::coloragent::TransformSupportDimension::channelLayout,
    "validateTransformBuffers should reject RGB destination storage for a CMYK transform");
}

void expectReadoutBaseMatches(
  const ocl::coloragent::ColourSampleReadoutResult& result,
  const std::vector<std::uint8_t>& layer,
  ocl::coloragent::RgbF64 sample,
  std::string_view provenance
) {
  expect(result.ok(), "sample readout base conversion should succeed");
  expect(result.layerContentProfileMaterialIdentity == ocl::coloragent::iccIdentityForBytes(layer),
    "sample readout should preserve layer profile material identity");
  expect(result.layerContentProvenance == provenance,
    "sample readout should preserve layer provenance");
  std::array<ocl::coloragent::RgbF64, 1> directInput{ sample };
  std::array<ocl::coloragent::D50LinearXyz, 1> directXyz{};
  expect(
    ocl::coloragent::evaluateRgbToD50XyzIcc(layer, directInput, directXyz).ok(),
    "test direct layer PCS evaluation should succeed"
  );
  const ocl::coloragent::D50Lab directLab = ocl::coloragent::d50XyzToLab(directXyz[0]);
  expectClose(result.pcsXyz.x, directXyz[0].x, 0.000000001,
    "sample readout PCS X should match ColorAgent ICC evaluation");
  expectClose(result.pcsXyz.y, directXyz[0].y, 0.000000001,
    "sample readout PCS Y should match ColorAgent ICC evaluation");
  expectClose(result.pcsXyz.z, directXyz[0].z, 0.000000001,
    "sample readout PCS Z should match ColorAgent ICC evaluation");
  expectClose(result.pcsLab.l, directLab.l, 0.000000001,
    "sample readout Lab L should match ColorAgent D50 Lab primitive");
  expectClose(result.pcsLab.a, directLab.a, 0.000000001,
    "sample readout Lab a should match ColorAgent D50 Lab primitive");
  expectClose(result.pcsLab.b, directLab.b, 0.000000001,
    "sample readout Lab b should match ColorAgent D50 Lab primitive");
}

ocl::coloragent::PreparedColourSampleReadout prepareReadoutOrFail(
  const ocl::coloragent::ColourSampleReadoutRequest& request
) {
  ocl::coloragent::PreparedColourSampleReadoutPreparationResult prepared =
    ocl::coloragent::prepareColourSampleReadout(request);
  if (!prepared.ok()) {
    throw std::runtime_error(
      prepared.reason.empty() ? "readout preparation should succeed" : prepared.reason
    );
  }
  return std::move(prepared.readout);
}

ocl::coloragent::ColourSampleReadoutResult readPreparedSample(
  const ocl::coloragent::ColourSampleReadoutRequest& request,
  ocl::coloragent::RgbF64 sample
) {
  ocl::coloragent::PreparedColourSampleReadout readout = prepareReadoutOrFail(request);
  return ocl::coloragent::readColourSample(readout, sample);
}

void readsColourSamplePcsAndProofCmyk() {
  const std::vector<std::uint8_t> layer = ocl::coloragent::srgbProfileIcc();
  const ocl::coloragent::RgbF64 sample{ 0.25, 0.5, 0.75 };
  ocl::coloragent::ColourSampleReadoutRequest request;
  request.layerContentProfileMaterial = layer;
  request.layerContentColorSpace = ocl::coloragent::ColorSpace{
    ocl::coloragent::characterizeIccProfile(layer)
  };
  request.layerContentProvenance = "test.publication.layer";
  const std::vector<std::uint8_t> proof = ocl::coloragent::usWebCoatedSwopProfileIcc();
  request.proofCmyk = ocl::coloragent::ColourSampleProofRequest{
    ocl::coloragent::ColorSpace{ ocl::coloragent::characterizeIccProfile(proof) },
    proof,
    "test.proof.swop"
  };

  const ocl::coloragent::PreparedColourSampleReadout prepared = prepareReadoutOrFail(request);
  expect(prepared.threadSafeReadOnly(), "prepared readout should advertise immutable shared read-only use");
  expect(prepared.layerContentProfileMaterialIdentity() == ocl::coloragent::iccIdentityForBytes(layer),
    "prepared readout should preserve exact layer material identity");
  expect(!prepared.layerContentBindingIdentity().empty(),
    "prepared readout should expose layer binding identity");
  expect(!prepared.proofCmykBindingIdentity().empty(),
    "prepared readout should expose proof binding identity when proof material is accepted");
  expect(prepared.identityInput().find("layer_binding=" + prepared.layerContentBindingIdentity()) !=
      std::string::npos,
    "readout identity should be layered over binding identity");
  expect(prepared.identityInput().find("proof_binding=" + prepared.proofCmykBindingIdentity()) !=
      std::string::npos,
    "readout identity should include proof binding identity");
  expect(prepared.identityInput().find("sample_representation=rgb-f64") != std::string::npos,
    "readout identity should include sample representation");
  expect(prepared.identityInput().find("proof_intent=relative-colorimetric") != std::string::npos,
    "readout identity should include proof intent");
  expect(prepared.identityInput().find("proof_bpc=false") != std::string::npos,
    "readout identity should include proof BPC");
  expect(prepared.identityInput().find("thread_safety=") == std::string::npos &&
      prepared.identityInput().find("lifetime=") == std::string::npos,
    "readout identity should not include implementation lifecycle statements");
  const ocl::coloragent::ColourSampleReadoutResult result =
    ocl::coloragent::readColourSample(prepared, sample);
  expectReadoutBaseMatches(result, layer, sample, "test.publication.layer");
  expect(result.layerContentColorSpaceIdentity ==
      ocl::coloragent::colorSpaceIdentity(*request.layerContentColorSpace),
    "sample readout should preserve layer ColorSpace identity");
  expect(result.proofStatus == ocl::coloragent::ColourSampleProofStatus::ok,
    "sample readout proof status should report available proof CMYK");
  expect(result.proofReason.empty(), "available proof CMYK should not carry a failure reason");
  expect(result.proofRenderingIntent == ocl::coloragent::RenderingIntent::relativeColorimetric,
    "sample readout should preserve proof rendering intent");
  expect(!result.proofBlackPointCompensation, "sample readout should preserve proof BPC");
  expect(result.proofCmyk.has_value(), "sample readout should return explicit proof CMYK when requested");
  expect(result.proofProfileMaterialIdentity == ocl::coloragent::iccIdentityForBytes(proof),
    "sample readout should preserve proof profile material identity");
  expect(result.proofProvenance == "test.proof.swop",
    "sample readout should preserve proof provenance");
  expect(result.proofCmyk->c >= 0.0 && result.proofCmyk->c <= 1.0 &&
      result.proofCmyk->m >= 0.0 && result.proofCmyk->m <= 1.0 &&
      result.proofCmyk->y >= 0.0 && result.proofCmyk->y <= 1.0 &&
      result.proofCmyk->k >= 0.0 && result.proofCmyk->k <= 1.0,
    "sample readout proof CMYK should return normalized component values");
}

void preparedColourSampleReadoutReusesStableMaterialForManyReads() {
  const std::vector<std::uint8_t> layer = ocl::coloragent::srgbProfileIcc();
  ocl::coloragent::ColourSampleReadoutRequest request;
  request.layerContentProfileMaterial = layer;
  request.layerContentColorSpace = ocl::coloragent::ColorSpace{
    ocl::coloragent::characterizeIccProfile(layer)
  };
  request.layerContentProvenance = "test.stable.layer";

  ocl::coloragent::resetColourSampleReadoutDiagnosticsForTests();
  std::string readoutIdentity;
  std::string bindingIdentity;
  {
    ocl::coloragent::PreparedColourSampleReadout prepared = prepareReadoutOrFail(request);
    readoutIdentity = prepared.identity();
    bindingIdentity = prepared.layerContentBindingIdentity();
    const ocl::coloragent::PreparedColourSampleReadoutDiagnostics afterPrepare =
      ocl::coloragent::colourSampleReadoutDiagnostics();
    expect(afterPrepare.preparationBuildCount == 1,
      "stable readout should prepare exactly once");
    expect(afterPrepare.iccParseCount == 1,
      "stable readout should parse ICC material exactly once during preparation");
    expect(afterPrepare.profileMaterialByteCopyCount == layer.size(),
      "stable readout should copy normalized material once during preparation");
    expect(afterPrepare.preparedReadCount == 0,
      "preparation alone should not count as a sample read");
    expect(afterPrepare.residentByteCount > 0,
      "prepared readout should report resident owner state while retained");
    expect(afterPrepare.residentHighWaterByteCount >= afterPrepare.residentByteCount,
      "prepared readout should report resident high-water bytes");

    for (std::size_t index = 0; index < 10000; ++index) {
      const double t = static_cast<double>(index % 251) / 250.0;
      const ocl::coloragent::ColourSampleReadoutResult result =
        ocl::coloragent::readColourSample(prepared, { t, 1.0 - t, 0.5 });
      expect(result.ok(), "prepared readout should read each stable sample");
      expect(result.layerContentProfileMaterialIdentity == ocl::coloragent::iccIdentityForBytes(layer),
        "prepared readout should preserve material identity for each read");
    }

    const ocl::coloragent::PreparedColourSampleReadoutDiagnostics afterReads =
      ocl::coloragent::colourSampleReadoutDiagnostics();
    expect(afterReads.preparationBuildCount == 1,
      "stable readout should not rebuild during repeated reads");
    expect(afterReads.iccParseCount == 1,
      "stable readout should not reparse ICC material during repeated reads");
    expect(afterReads.profileMaterialByteCopyCount == layer.size(),
      "stable readout should not copy profile material during repeated reads");
    expect(afterReads.preparedReadCount == 10000,
      "stable readout should count each prepared sample read");
    expect(prepared.identity() == readoutIdentity,
      "prepared readout identity should remain stable across reads");
    expect(prepared.layerContentBindingIdentity() == bindingIdentity,
      "prepared binding identity should remain stable across reads");
  }
  const ocl::coloragent::PreparedColourSampleReadoutDiagnostics afterRelease =
    ocl::coloragent::colourSampleReadoutDiagnostics();
  expect(afterRelease.residentByteCount == 0,
    "prepared readout resident bytes should return to baseline after release");
  expect(afterRelease.releaseCount == 1,
    "prepared readout should report one explicit handle lifetime release");
}

void convertsD50XyzToLabWithReferenceValues() {
  const ocl::coloragent::D50Lab black =
    ocl::coloragent::d50XyzToLab(ocl::coloragent::D50LinearXyz{ 0.0, 0.0, 0.0 });
  expectClose(black.l, 0.0, 0.000000000001, "D50 Lab black L should be zero");
  expectClose(black.a, 0.0, 0.000000000001, "D50 Lab black a should be zero");
  expectClose(black.b, 0.0, 0.000000000001, "D50 Lab black b should be zero");

  const ocl::coloragent::D50Lab white =
    ocl::coloragent::d50XyzToLab(ocl::coloragent::D50LinearXyz{ 0.9642, 1.0, 0.8249 });
  expectClose(white.l, 100.0, 0.000000000001, "D50 Lab white L should be 100");
  expectClose(white.a, 0.0, 0.000000000001, "D50 Lab white a should be zero");
  expectClose(white.b, 0.0, 0.000000000001, "D50 Lab white b should be zero");

  const ocl::coloragent::D50Lab chromatic =
    ocl::coloragent::d50XyzToLab(ocl::coloragent::D50LinearXyz{ 0.5, 0.25, 0.1 });
  expectClose(chromatic.l, 57.075420893902646, 0.000000000001,
    "D50 Lab chromatic L should match reference math");
  expectClose(chromatic.a, 86.72201753127584, 0.000000000001,
    "D50 Lab chromatic a should match reference math");
  expectClose(chromatic.b, 27.00858486175004, 0.000000000001,
    "D50 Lab chromatic b should match reference math");
}

void colourSampleReadoutRejectsMissingOrUnsupportedProfiles() {
  ocl::coloragent::ColourSampleReadoutRequest missing;
  missing.layerContentColorSpace = ocl::coloragent::ColorSpace{
    ocl::coloragent::characterizeIccProfile(ocl::coloragent::srgbProfileIcc())
  };
  const ocl::coloragent::PreparedColourSampleReadoutPreparationResult missingResult =
    ocl::coloragent::prepareColourSampleReadout(missing);
  expect(!missingResult.ok(), "sample readout should reject missing layer material");
  expect(missingResult.status ==
      ocl::coloragent::ColourSampleReadoutStatus::missingLayerContentProfileMaterial,
    "missing layer material should be a typed failure");

  ocl::coloragent::ColourSampleReadoutRequest mismatchedNamed;
  mismatchedNamed.layerContentProfileMaterial = ocl::coloragent::displayP3ProfileIcc();
  mismatchedNamed.layerContentColorSpace = ocl::coloragent::ColorSpace{
    ocl::coloragent::NamedColorSpace{
      ocl::coloragent::NamedProfileId::parse(ocl::coloragent::kSrgbProfile),
      std::nullopt
    }
  };
  const ocl::coloragent::PreparedColourSampleReadoutPreparationResult mismatchedNamedResult =
    ocl::coloragent::prepareColourSampleReadout(mismatchedNamed);
  expect(!mismatchedNamedResult.ok(), "sample readout should reject mismatched named/material pairs");
  expect(mismatchedNamedResult.status == ocl::coloragent::ColourSampleReadoutStatus::unsupportedLayerContentProfile,
    "mismatched named/material pairs should fail the base layer conversion");

  ocl::coloragent::ColourSampleReadoutRequest unsupported;
  const ocl::coloragent::RgbF64 unsupportedSample{ 0.1, 0.2, 0.3 };
  unsupported.layerContentProfileMaterial = ocl::coloragent::srgbProfileIcc();
  unsupported.layerContentColorSpace = ocl::coloragent::ColorSpace{
    ocl::coloragent::characterizeIccProfile(unsupported.layerContentProfileMaterial)
  };
  const std::vector<std::uint8_t> displayP3 = ocl::coloragent::displayP3ProfileIcc();
  unsupported.proofCmyk = ocl::coloragent::ColourSampleProofRequest{
    ocl::coloragent::ColorSpace{ ocl::coloragent::characterizeIccProfile(displayP3) },
    displayP3,
    "test.unsupported.rgb-proof"
  };
  const ocl::coloragent::ColourSampleReadoutResult unsupportedResult =
    readPreparedSample(unsupported, unsupportedSample);
  expectReadoutBaseMatches(
    unsupportedResult,
    unsupported.layerContentProfileMaterial,
    unsupportedSample,
    std::string_view{}
  );
  expect(unsupportedResult.proofStatus == ocl::coloragent::ColourSampleProofStatus::unsupportedProofProfile,
    "unsupported proof profile should be proof-local");
  expect(unsupportedResult.proofReason.find("CMYK ICC material") != std::string::npos,
    "unsupported proof profile should carry a proof-local reason");

  ocl::coloragent::ColourSampleReadoutRequest unsupportedCmyk = unsupported;
  unsupportedCmyk.proofCmyk.reset();
  std::vector<std::uint8_t> alteredSwop = ocl::coloragent::usWebCoatedSwopProfileIcc();
  const std::string swopDescription = "U.S. Web Coated (SWOP) v2";
  const auto description =
    std::search(alteredSwop.begin(), alteredSwop.end(), swopDescription.begin(), swopDescription.end());
  expect(description != alteredSwop.end(), "test SWOP fixture should contain its description");
  *(description + static_cast<std::ptrdiff_t>(swopDescription.size() - 1)) = static_cast<std::uint8_t>('3');
  unsupportedCmyk.proofCmyk = ocl::coloragent::ColourSampleProofRequest{
    ocl::coloragent::ColorSpace{ ocl::coloragent::characterizeIccProfile(alteredSwop) },
    alteredSwop,
    "test.unsupported.cmyk-proof"
  };
  const ocl::coloragent::ColourSampleReadoutResult unsupportedCmykResult =
    readPreparedSample(unsupportedCmyk, unsupportedSample);
  expectReadoutBaseMatches(
    unsupportedCmykResult,
    unsupportedCmyk.layerContentProfileMaterial,
    unsupportedSample,
    std::string_view{}
  );
  expect(unsupportedCmykResult.proofStatus == ocl::coloragent::ColourSampleProofStatus::proofUnavailable,
    "unsupported CMYK proof material should be proof-local unavailable");
  expect(unsupportedCmykResult.proofProfileMaterialIdentity == ocl::coloragent::iccIdentityForBytes(alteredSwop),
    "unsupported CMYK proof material should preserve proof profile identity");

  ocl::coloragent::ColourSampleReadoutRequest unsupportedPolicy = unsupported;
  unsupportedPolicy.proofCmyk = ocl::coloragent::ColourSampleProofRequest{
    ocl::coloragent::ColorSpace{
      ocl::coloragent::characterizeIccProfile(ocl::coloragent::usWebCoatedSwopProfileIcc())
    },
    ocl::coloragent::usWebCoatedSwopProfileIcc(),
    "test.unsupported.proof-policy",
    ocl::coloragent::RenderingIntent::relativeColorimetric,
    true
  };
  const ocl::coloragent::ColourSampleReadoutResult unsupportedPolicyResult =
    readPreparedSample(unsupportedPolicy, unsupportedSample);
  expectReadoutBaseMatches(
    unsupportedPolicyResult,
    unsupportedPolicy.layerContentProfileMaterial,
    unsupportedSample,
    std::string_view{}
  );
  expect(unsupportedPolicyResult.proofRenderingIntent == ocl::coloragent::RenderingIntent::relativeColorimetric,
    "proof policy failure should preserve requested intent");
  expect(unsupportedPolicyResult.proofBlackPointCompensation,
    "proof policy failure should preserve requested BPC");
  expect(unsupportedPolicyResult.proofStatus == ocl::coloragent::ColourSampleProofStatus::proofUnavailable,
    "unsupported proof intent/BPC should be proof-local unavailable");
  expect(unsupportedPolicyResult.proofReason.find("black-point compensation disabled") != std::string::npos,
    "unsupported proof intent/BPC should carry transform unavailability reason");

  ocl::coloragent::resetColourSampleReadoutDiagnosticsForTests();
  ocl::coloragent::ColourSampleReadoutRequest oversizedProof = unsupported;
  oversizedProof.proofCmyk = ocl::coloragent::ColourSampleProofRequest{
    ocl::coloragent::ColorSpace{
      ocl::coloragent::characterizeIccProfile(ocl::coloragent::usWebCoatedSwopProfileIcc())
    },
    std::vector<std::uint8_t>(ocl::coloragent::kColourSampleReadoutMaxProfileMaterialBytes + 1, 0),
    "test.oversized.proof"
  };
  const ocl::coloragent::PreparedColourSampleReadout oversizedPrepared =
    prepareReadoutOrFail(oversizedProof);
  expect(oversizedPrepared.proofCmykBindingIdentity().empty(),
    "oversized rejected proof material should not receive a proof binding identity");
  expect(oversizedPrepared.identityInput().find("proof_binding=none") != std::string::npos,
    "oversized rejected proof material should not enter readout identity through a hashed input token");
  const ocl::coloragent::PreparedColourSampleReadoutDiagnostics oversizedDiagnostics =
    ocl::coloragent::colourSampleReadoutDiagnostics();
  expect(oversizedDiagnostics.iccParseCount == 1,
    "oversized rejected proof material should not be parsed or hashed after bound rejection");
}

ocl::coloragent::IccProfileStatus identityD50Transform(
  ocl::coloragent::D50LinearXyz input,
  ocl::coloragent::D50LinearXyz& output,
  void*
) {
  output = input;
  return {};
}

void writesGeneratedMatrixTrcProfileArtifacts() {
  ocl::coloragent::IccProfileArtifact artifact;
  const ocl::coloragent::IccProfileStatus status =
    ocl::coloragent::writeMatrixTrcRgbProfileIccArtifact({}, artifact);
  expect(status.ok(), "ColorAgent should write matrix/TRC profile artifacts");
  expect(!artifact.normalizedBytes.empty(), "matrix/TRC artifact should contain validated bytes");
  expect(artifact.identity.rfind("icc-", 0) == 0, "matrix/TRC artifact should receive ICC identity");

  const ocl::coloragent::ProfileValidationResult validated =
    ocl::coloragent::validateAndNormalizeProfile(artifact.normalizedBytes);
  expect(validated.valid(), "generated matrix/TRC profile should be validated");
  expect(validated.identity == artifact.identity, "artifact identity should match validated profile identity");
  const ocl::coloragent::ProfileInspection inspection =
    ocl::coloragent::inspectProfile(artifact.normalizedBytes);
  expect(inspection.isRgb, "generated matrix/TRC profile should be RGB");
  expect(inspection.hasMatrixRgb, "generated matrix/TRC profile should have matrix colorants");
  expect(inspection.hasSharedRgbTrc, "generated matrix/TRC profile should have shared TRC");
}

void evaluatesLegacyA2BLutProfiles() {
  const struct {
    const char* name;
    std::vector<std::uint8_t> profile;
    double tolerance;
  } fixtures[] = {
    { "mft1", rgbA2BIcc(identityMft1A2BTag()), 0.012 },
    { "mft2", rgbA2BIcc(identityMft2A2BTag()), 0.0002 }
  };

  const std::array<ocl::coloragent::RgbF64, 3> input{ {
    { 0.0, 0.5, 1.0 },
    { 0.25, 0.5, 0.75 },
    { 1.0, 0.0, 0.25 }
  } };

  for (const auto& fixture : fixtures) {
    const ocl::coloragent::ProfileValidationResult validated =
      ocl::coloragent::validateAndNormalizeProfile(fixture.profile);
    expect(validated.valid(), "legacy A2B LUT fixture should validate");

    std::array<ocl::coloragent::D50LinearXyz, input.size()> output{};
    const ocl::coloragent::IccProfileStatus status =
      ocl::coloragent::evaluateRgbToD50XyzIcc(fixture.profile, input, output);
    expect(status.ok(), "legacy A2B LUT fixture should evaluate natively");
    for (std::size_t index = 0; index < input.size(); ++index) {
      expectClose(output[index].x, input[index].r, fixture.tolerance, "legacy A2B LUT X should follow red");
      expectClose(output[index].y, input[index].g, fixture.tolerance, "legacy A2B LUT Y should follow green");
      expectClose(output[index].z, input[index].b, fixture.tolerance, "legacy A2B LUT Z should follow blue");
    }

    ocl::coloragent::SourceProfile sourceProfile;
    sourceProfile.iccProfile = fixture.profile;
    ocl::coloragent::TransformOptions options;
    options.destination.profile = std::string(ocl::coloragent::kSrgbLinearProfile);
    const ocl::coloragent::ColorTransformPlan plan =
      ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, options);
    expect(plan.transformAvailable, "legacy A2B LUT fixture should compile to an executable TransformProgram");
    expect(plan.transformProgram != nullptr, "legacy A2B LUT fixture should expose a TransformProgram");
    expect(plan.transformProgram->kind == ocl::coloragent::TransformProgramKind::lutRgb,
      "legacy A2B LUT fixture should lower to LUT RGB IR");
    expect(plan.transformProgram->serialized.find(std::string("source_lut_type=") + fixture.name) != std::string::npos,
      "legacy A2B LUT fixture should serialize the source LUT tag type");

    ocl::coloragent::ProfileGamutOptions gamutOptions;
    gamutOptions.coordinateSpace = ocl::coloragent::ProfileGamutCoordinateSpace::xyz;
    gamutOptions.gridPointsPerAxis = 3;
    ocl::coloragent::ProfileGamutMesh mesh;
    expect(
      ocl::coloragent::buildProfileGamutMesh(fixture.profile, gamutOptions, mesh).ok(),
      "legacy A2B LUT fixture should build a native ColorAgent gamut mesh"
    );
    expectValidGamutMesh(mesh, ocl::coloragent::ProfileGamutCoordinateSpace::xyz, 3, validated.identity);
  }
}

void evaluatesMabA2BStageCombinations() {
  const struct {
    const char* name;
    std::vector<std::uint8_t> profile;
    std::array<ocl::coloragent::D50LinearXyz, 2> expected;
    std::size_t expectedLinearOperationCount;
  } fixtures[] = {
    {
      "mAB B-only",
      rgbA2BIcc(mabBOnlyA2BTag()),
      { {
        { 0.25, 0.0625, 0.5625 },
        { 0.81, 0.04, 0.01 }
      } },
      4
    },
    {
      "mAB A-CLUT-M-matrix-B",
      rgbA2BIcc(mabFullA2BTag()),
      { {
        { 0.25, 0.078125, 0.421875 },
        { 0.53, 0.0725, 0.0075 }
      } },
      7
    }
  };
  const std::array<ocl::coloragent::RgbF64, 2> input{ {
    { 0.5, 0.25, 0.75 },
    { 0.9, 0.2, 0.1 }
  } };

  for (const auto& fixture : fixtures) {
    const ocl::coloragent::ProfileValidationResult validated =
      ocl::coloragent::validateAndNormalizeProfile(fixture.profile);
    expect(validated.valid(), "mAB A2B fixture should validate");

    std::array<ocl::coloragent::D50LinearXyz, input.size()> output{};
    const ocl::coloragent::IccProfileStatus status =
      ocl::coloragent::evaluateRgbToD50XyzIcc(fixture.profile, input, output);
    expect(status.ok(), "mAB A2B fixture should evaluate natively");
    for (std::size_t index = 0; index < input.size(); ++index) {
      expectClose(output[index].x, fixture.expected[index].x, 0.00002, "mAB A2B X should match staged evaluation");
      expectClose(output[index].y, fixture.expected[index].y, 0.00002, "mAB A2B Y should match staged evaluation");
      expectClose(output[index].z, fixture.expected[index].z, 0.00002, "mAB A2B Z should match staged evaluation");
    }

    ocl::coloragent::SourceProfile sourceProfile;
    sourceProfile.iccProfile = fixture.profile;
    ocl::coloragent::TransformOptions options;
    options.destination.profile = std::string(ocl::coloragent::kSrgbLinearProfile);
    const ocl::coloragent::ColorTransformPlan plan =
      ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, options);
    expect(plan.transformAvailable, "mAB A2B fixture should compile to an executable TransformProgram");
    expect(plan.transformProgram != nullptr, "mAB A2B fixture should expose a TransformProgram");
    expect(plan.transformProgram->kind == ocl::coloragent::TransformProgramKind::lutRgb,
      "mAB A2B fixture should lower to LUT RGB IR");
    expect(plan.transformProgram->operations.size() == fixture.expectedLinearOperationCount,
      "mAB A2B fixture should expose the expected linear-output operation topology");
    expect(plan.transformProgram->serialized.find("source_lut_type=mAB ") != std::string::npos,
      "mAB A2B fixture should serialize the source LUT type");
    if (std::string_view(fixture.name) == "mAB A-CLUT-M-matrix-B") {
      expect(plan.transformProgram->serialized.find("role:icc-atob-middle-curves") != std::string::npos,
        "full mAB A2B fixture should serialize M curves");
      expect(plan.transformProgram->serialized.find("role:icc-atob-matrix") != std::string::npos,
        "full mAB A2B fixture should serialize matrix stage");
      const auto matrixOperation = std::find_if(
        plan.transformProgram->operations.begin(),
        plan.transformProgram->operations.end(),
        [](const ocl::coloragent::TransformProgramOperation& operation) {
          return operation.stageRole == ocl::coloragent::TransformProgramStageRole::iccAtoBMatrix;
        }
      );
      expect(matrixOperation != plan.transformProgram->operations.end(),
        "full mAB A2B fixture should expose matrix operation");
      expectClose(matrixOperation->matrixOffsets[0], 0.125, 0.0000001,
        "full mAB A2B matrix should expose X offset");
      expectClose(matrixOperation->matrixOffsets[1], 0.0625, 0.0000001,
        "full mAB A2B matrix should expose Y offset");
    }
  }
}

void writesGeneratedSampledProfileArtifacts() {
  ocl::coloragent::MatrixTrcRgbProfile source;
  source.rgbToD50Xyz = {{
    {{ 0x00006fa2 / 65536.0f, 0x00006299 / 65536.0f, 0x000024a0 / 65536.0f, 0.0f }},
    {{ 0x000038f5 / 65536.0f, 0x0000b785 / 65536.0f, 0x00000f84 / 65536.0f, 0.0f }},
    {{ 0x00000390 / 65536.0f, 0x000018da / 65536.0f, 0x0000b6cf / 65536.0f, 0.0f }}
  }};

  ocl::coloragent::IccProfileArtifact artifact;
  const ocl::coloragent::IccProfileStatus status =
    ocl::coloragent::writeSampledRgbD50XyzProfileIccArtifact(
      source,
      ocl::coloragent::IccSamplingPolicy{
        ocl::coloragent::IccSamplingPolicyKind::regularRgbGrid,
        17,
        17
      },
      identityD50Transform,
      nullptr,
      artifact
    );
  expect(status.ok(), "ColorAgent should write sampled profile artifacts");
  expect(!artifact.normalizedBytes.empty(), "sampled artifact should contain validated bytes");
  expect(artifact.identity.rfind("icc-", 0) == 0, "sampled artifact should receive ICC identity");

  ocl::coloragent::IccProfileArtifact matrixArtifact;
  expect(
    ocl::coloragent::writeMatrixTrcRgbProfileIccArtifact(source, matrixArtifact).ok(),
    "ColorAgent should write an equivalent matrix/TRC artifact"
  );
  ocl::coloragent::SourceProfile sampledSource;
  sampledSource.iccProfile = artifact.normalizedBytes;
  ocl::coloragent::SourceProfile matrixSource;
  matrixSource.iccProfile = matrixArtifact.normalizedBytes;
  ocl::coloragent::TransformOptions transformOptions;
  transformOptions.destination.profile = std::string(ocl::coloragent::kRec2020LinearProfile);
  const ocl::coloragent::ColorTransformPlan sampledPlan =
    ocl::coloragent::compileColorTransform(rgbU8Format(), sampledSource, transformOptions);
  const ocl::coloragent::ColorTransformPlan matrixPlan =
    ocl::coloragent::compileColorTransform(rgbU8Format(), matrixSource, transformOptions);
  expect(sampledPlan.transformAvailable, "sampled A2B ICC should compile to a native ColorAgent TransformProgram");
  expect(sampledPlan.transformProgram != nullptr, "sampled A2B ICC should expose a TransformProgram");
  expect(sampledPlan.transformProgram->kind == ocl::coloragent::TransformProgramKind::lutRgb,
    "sampled A2B ICC should lower to LUT RGB IR");
  expect(sampledPlan.transformProgram->serialized.find("program_kind=lut-rgb") != std::string::npos,
    "sampled A2B TransformProgram should serialize its LUT kind");
  expect(matrixPlan.transformAvailable && matrixPlan.transformProgram != nullptr,
    "equivalent matrix/TRC ICC should compile for comparison");
  ocl::coloragent::ProfileGamutOptions gamutOptions;
  gamutOptions.coordinateSpace = ocl::coloragent::ProfileGamutCoordinateSpace::lab;
  gamutOptions.gridPointsPerAxis = 4;
  ocl::coloragent::ProfileGamutMesh sampledMesh;
  expect(
    ocl::coloragent::buildProfileGamutMesh(artifact.normalizedBytes, gamutOptions, sampledMesh).ok(),
    "sampled A2B ICC should build a native ColorAgent gamut mesh"
  );
  expectValidGamutMesh(sampledMesh, ocl::coloragent::ProfileGamutCoordinateSpace::lab, 4, artifact.identity);

  const std::array<ocl::coloragent::RgbF64, 3> input{ {
    { 0.0, 0.0, 0.0 },
    { 0.5, 0.5, 0.5 },
    { 1.0, 0.25, 0.75 }
  } };
  std::array<ocl::coloragent::D50LinearXyz, input.size()> output{};
  const ocl::coloragent::IccProfileStatus evaluateStatus =
    ocl::coloragent::evaluateRgbToD50XyzIcc(
      artifact.normalizedBytes,
      input,
      output
    );
  expect(evaluateStatus.ok(), "ColorAgent should evaluate generated sampled ICC profiles");
  for (std::size_t index = 0; index < input.size(); ++index) {
    const double expectedX =
      source.rgbToD50Xyz[0][0] * input[index].r +
      source.rgbToD50Xyz[0][1] * input[index].g +
      source.rgbToD50Xyz[0][2] * input[index].b;
    const double expectedY =
      source.rgbToD50Xyz[1][0] * input[index].r +
      source.rgbToD50Xyz[1][1] * input[index].g +
      source.rgbToD50Xyz[1][2] * input[index].b;
    const double expectedZ =
      source.rgbToD50Xyz[2][0] * input[index].r +
      source.rgbToD50Xyz[2][1] * input[index].g +
      source.rgbToD50Xyz[2][2] * input[index].b;
    expectClose(output[index].x, expectedX, 0.006, "sampled ICC PCS X should match callback");
    expectClose(output[index].y, expectedY, 0.006, "sampled ICC PCS Y should match callback");
    expectClose(output[index].z, expectedZ, 0.006, "sampled ICC PCS Z should match callback");

    const std::array<double, 3> sampledRgb = ocl::coloragent::transformFloatRgb(
      sampledPlan,
      input[index].r,
      input[index].g,
      input[index].b
    );
    const std::array<double, 3> matrixRgb = ocl::coloragent::transformFloatRgb(
      matrixPlan,
      input[index].r,
      input[index].g,
      input[index].b
    );
    expectClose(sampledRgb[0], matrixRgb[0], 0.006, "native sampled LUT red should match matrix/TRC reference");
    expectClose(sampledRgb[1], matrixRgb[1], 0.006, "native sampled LUT green should match matrix/TRC reference");
    expectClose(sampledRgb[2], matrixRgb[2], 0.006, "native sampled LUT blue should match matrix/TRC reference");
  }
}

void writesGeneratedSampledColorProgramProfileArtifacts() {
  ocl::coloragent::ColorProgram program;
  program.label = "color-program-sampled-icc-proof";
  program.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  program.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;

  const auto scale = appendTestTripletParameters(program, "icc-affine.scale", { 0.5f, 0.5f, 0.5f });
  const auto offset = appendTestTripletParameters(program, "icc-affine.offset", { 0.1f, 0.2f, 0.3f });
  ocl::coloragent::ColorProgramOperation affine;
  affine.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  affine.label = "icc-affine";
  affine.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  affine.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  affine.componentAffine.scale = scale;
  affine.componentAffine.offset = offset;
  program.operations.push_back(affine);

  ocl::coloragent::FinalizedColorProgram finalized;
  expect(ocl::coloragent::finalizeColorProgram(program, finalized).ok(),
    "ColorProgram ICC source should finalize");
  const auto snapshot =
    ocl::coloragent::captureParameterSnapshot(program, ocl::coloragent::defaultParameterBlock(program));

  ocl::coloragent::IccProfileArtifact artifact;
  const ocl::coloragent::IccProfileStatus status =
    ocl::coloragent::writeSampledRgbD50XyzColorProgramIccArtifact(
      ocl::coloragent::MatrixTrcRgbProfile{},
      ocl::coloragent::IccSamplingPolicy{
        ocl::coloragent::IccSamplingPolicyKind::regularRgbGrid,
        5,
        5
      },
      finalized,
      snapshot,
      artifact
    );
  expect(status.ok(), "ColorAgent should write sampled ColorProgram ICC artifacts");
  expect(!artifact.normalizedBytes.empty(), "sampled ColorProgram artifact should contain validated bytes");
  expect(artifact.identity.rfind("icc-", 0) == 0, "sampled ColorProgram artifact should receive ICC identity");

  const std::array<ocl::coloragent::RgbF64, 3> input{ {
    { 0.0, 0.0, 0.0 },
    { 0.5, 0.5, 0.5 },
    { 1.0, 0.25, 0.75 }
  } };
  std::array<ocl::coloragent::D50LinearXyz, input.size()> output{};
  const ocl::coloragent::IccProfileStatus evaluateStatus =
    ocl::coloragent::evaluateRgbToD50XyzIcc(artifact.normalizedBytes, input, output);
  expect(evaluateStatus.ok(), "ColorAgent should evaluate generated sampled ColorProgram ICC profiles");
  for(std::size_t index = 0; index < input.size(); ++index) {
    expectClose(output[index].x, input[index].r * 0.5 + 0.1, 0.006,
      "sampled ColorProgram ICC PCS X should match ColorProgram");
    expectClose(output[index].y, input[index].g * 0.5 + 0.2, 0.006,
      "sampled ColorProgram ICC PCS Y should match ColorProgram");
    expectClose(output[index].z, input[index].b * 0.5 + 0.3, 0.006,
      "sampled ColorProgram ICC PCS Z should match ColorProgram");
  }

  ocl::coloragent::ColorProgram extendedProgram;
  extendedProgram.label = "color-program-sampled-icc-extended-carrier-proof";
  extendedProgram.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  extendedProgram.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  const auto extendedScale =
    appendTestTripletParameters(extendedProgram, "icc-extended.scale", { 2.5f, 1.0f, 1.0f });
  const auto extendedOffset =
    appendTestTripletParameters(extendedProgram, "icc-extended.offset", { 0.0f, 0.0f, 0.0f });
  ocl::coloragent::ColorProgramOperation extendedAffine;
  extendedAffine.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  extendedAffine.label = "icc-extended-affine";
  extendedAffine.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  extendedAffine.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  extendedAffine.componentAffine.scale = extendedScale;
  extendedAffine.componentAffine.offset = extendedOffset;
  extendedProgram.operations.push_back(extendedAffine);

  ocl::coloragent::FinalizedColorProgram finalizedExtended;
  expect(ocl::coloragent::finalizeColorProgram(extendedProgram, finalizedExtended).ok(),
    "extended ColorProgram ICC source should finalize");
  const auto extendedSnapshot =
    ocl::coloragent::captureParameterSnapshot(
      extendedProgram,
      ocl::coloragent::defaultParameterBlock(extendedProgram)
    );
  const ocl::coloragent::IccSamplingPolicy strictCarrierPolicy{
    ocl::coloragent::IccSamplingPolicyKind::regularRgbGrid,
    3,
    3,
    ocl::coloragent::IccCarrierRangePolicy::boundedD50XyzRejectOutOfRange
  };
  expect(
    ocl::coloragent::writeSampledRgbD50XyzColorProgramIccArtifact(
      ocl::coloragent::MatrixTrcRgbProfile{},
      strictCarrierPolicy,
      finalizedExtended,
      extendedSnapshot,
      artifact
    ).code == ocl::coloragent::IccProfileStatusCode::invalidSample,
    "strict bounded ICC carrier should reject extended ColorProgram samples"
  );
  const ocl::coloragent::IccSamplingPolicy clippingCarrierPolicy{
    ocl::coloragent::IccSamplingPolicyKind::regularRgbGrid,
    3,
    3,
    ocl::coloragent::IccCarrierRangePolicy::boundedD50XyzClip
  };
  expect(
    ocl::coloragent::writeSampledRgbD50XyzColorProgramIccArtifact(
      ocl::coloragent::MatrixTrcRgbProfile{},
      clippingCarrierPolicy,
      finalizedExtended,
      extendedSnapshot,
      artifact
    ).ok(),
    "explicit bounded ICC carrier clipping should preserve the previous sampled ICC behavior"
  );
}

void buildsProfileGamutMeshes() {
  const std::filesystem::path profileDir = OCL_COLORAGENT_PROFILE_DIR;
  expect(!profileDir.empty(), "profile directory should be provided by CMake");
  const std::vector<std::uint8_t> srgb = readBinaryFile((profileDir / "srgb.icc").string());
  const std::array<ocl::coloragent::ProfileGamutCoordinateSpace, 5> coordinateSpaces{
    ocl::coloragent::ProfileGamutCoordinateSpace::xyz,
    ocl::coloragent::ProfileGamutCoordinateSpace::xyy,
    ocl::coloragent::ProfileGamutCoordinateSpace::lab,
    ocl::coloragent::ProfileGamutCoordinateSpace::luv,
    ocl::coloragent::ProfileGamutCoordinateSpace::yuv
  };

  for(const BuiltInProfileFixture& fixture : builtInProfileFixtures()) {
    const std::vector<std::uint8_t> profile =
      readBinaryFile((profileDir / std::string(fixture.filename)).string());
    for(const auto coordinateSpace : coordinateSpaces) {
      ocl::coloragent::ProfileGamutOptions options;
      options.coordinateSpace = coordinateSpace;
      options.gridPointsPerAxis = 4;
      ocl::coloragent::ProfileGamutMesh mesh;
      const ocl::coloragent::IccProfileStatus status =
        ocl::coloragent::buildProfileGamutMesh(std::span<const std::uint8_t>(profile), options, mesh);
      expect(status.ok(), "built-in RGB profile gamut mesh should build in every coordinate space");
      expectValidGamutMesh(mesh, coordinateSpace, 4, fixture.identity);
      expect(mesh.chromaticities.red.has_value(), "built-in gamut mesh should include red primary");
      expect(mesh.chromaticities.green.has_value(), "built-in gamut mesh should include green primary");
      expect(mesh.chromaticities.blue.has_value(), "built-in gamut mesh should include blue primary");
      expect(mesh.chromaticities.white.has_value(), "built-in gamut mesh should include white point");
    }
  }

  ocl::coloragent::ProfileGamutOptions options;
  options.coordinateSpace = ocl::coloragent::ProfileGamutCoordinateSpace::lab;
  options.gridPointsPerAxis = 5;
  ocl::coloragent::ProfileGamutMesh mesh;
  const ocl::coloragent::IccProfileStatus status =
    ocl::coloragent::buildProfileGamutMesh(std::span<const std::uint8_t>(srgb), options, mesh);
  expect(status.ok(), "profile gamut mesh should build for sRGB");
  expectValidGamutMesh(mesh, ocl::coloragent::ProfileGamutCoordinateSpace::lab, 5, "icc-3sJzRao8ySW6TFeth");
  expect(mesh.chromaticities.red.has_value(), "profile gamut mesh should include profile primaries");
  expect(mesh.chromaticities.green.has_value(), "sRGB gamut mesh should include its green primary");
  expect(mesh.chromaticities.blue.has_value(), "sRGB gamut mesh should include its blue primary");
  expect(mesh.chromaticities.white.has_value(), "sRGB gamut mesh should include its white point");
  expectClose(mesh.chromaticities.red->x, 0.6400, 0.0005,
    "sRGB gamut mesh should recover the standard red x chromaticity");
  expectClose(mesh.chromaticities.red->y, 0.3300, 0.0005,
    "sRGB gamut mesh should recover the standard red y chromaticity");
  expectClose(mesh.chromaticities.green->x, 0.3000, 0.0005,
    "sRGB gamut mesh should recover the standard green x chromaticity");
  expectClose(mesh.chromaticities.green->y, 0.6000, 0.0005,
    "sRGB gamut mesh should recover the standard green y chromaticity");
  expectClose(mesh.chromaticities.blue->x, 0.1500, 0.0005,
    "sRGB gamut mesh should recover the standard blue x chromaticity");
  expectClose(mesh.chromaticities.blue->y, 0.0600, 0.0005,
    "sRGB gamut mesh should recover the standard blue y chromaticity");
  expectClose(mesh.chromaticities.white->x, 0.3127, 0.0005,
    "sRGB gamut mesh should recover the standard D65 white x chromaticity");
  expectClose(mesh.chromaticities.white->y, 0.3290, 0.0005,
    "sRGB gamut mesh should recover the standard D65 white y chromaticity");
  expectClose(mesh.vertices.front().x, 0.0, 0.000001, "black Lab gamut vertex L should be zero");

  options.coordinateSpace = ocl::coloragent::ProfileGamutCoordinateSpace::xyy;
  options.gridPointsPerAxis = 3;
  ocl::coloragent::ProfileGamutMesh xyyMesh;
  expect(
    ocl::coloragent::buildProfileGamutMesh(std::span<const std::uint8_t>(srgb), options, xyyMesh).ok(),
    "profile gamut mesh should support xyY output"
  );
  expectValidGamutMesh(xyyMesh, ocl::coloragent::ProfileGamutCoordinateSpace::xyy, 3, "icc-3sJzRao8ySW6TFeth");
  expect(xyyMesh.vertices.front().sourceR == 0.0 && xyyMesh.vertices.front().sourceG == 0.0 &&
      xyyMesh.vertices.front().sourceB == 0.0,
    "xyY gamut mesh first vertex should remain the sampled black source coordinate");
  expect(xyyMesh.vertices.front().x > 0.3 && xyyMesh.vertices.front().x < 0.4,
    "xyY black vertex should pin chromaticity to PCS white instead of origin");
  expect(xyyMesh.vertices.front().y > 0.3 && xyyMesh.vertices.front().y < 0.4,
    "xyY black vertex should pin chromaticity to PCS white instead of origin");
  expectClose(xyyMesh.vertices.front().z, 0.0, 0.000001,
    "xyY black vertex should retain zero luminance");

  options.coordinateSpace = ocl::coloragent::ProfileGamutCoordinateSpace::yuv;
  ocl::coloragent::ProfileGamutMesh yuvMesh;
  expect(
    ocl::coloragent::buildProfileGamutMesh(std::span<const std::uint8_t>(srgb), options, yuvMesh).ok(),
    "profile gamut mesh should support CIE Yuv output"
  );
  expectValidGamutMesh(yuvMesh, ocl::coloragent::ProfileGamutCoordinateSpace::yuv, 3, "icc-3sJzRao8ySW6TFeth");
  expectClose(yuvMesh.vertices.front().x, 0.0, 0.000001,
    "Yuv black vertex should retain zero luminance");
  expect(yuvMesh.vertices.front().y > 0.1 && yuvMesh.vertices.front().z > 0.1,
    "Yuv black vertex should pin chromaticity to white instead of origin");

  const std::vector<std::uint8_t> displayP3 = readBinaryFile((profileDir / "display-p3.icc").string());
  options.coordinateSpace = ocl::coloragent::ProfileGamutCoordinateSpace::xyz;
  options.gridPointsPerAxis = 5;
  ocl::coloragent::ProfileGamutMesh p3Mesh;
  expect(
    ocl::coloragent::buildProfileGamutMesh(std::span<const std::uint8_t>(displayP3), options, p3Mesh).ok(),
    "Display P3 gamut mesh should build for preview-colour proof"
  );
  const bool hasConvertedPreviewColour = std::any_of(
    p3Mesh.vertices.begin(),
    p3Mesh.vertices.end(),
    [](const ocl::coloragent::ProfileGamutVertex& vertex) {
      return std::abs(vertex.displayR - vertex.sourceR) > 0.00001 ||
        std::abs(vertex.displayG - vertex.sourceG) > 0.00001 ||
        std::abs(vertex.displayB - vertex.sourceB) > 0.00001;
    }
  );
  expect(hasConvertedPreviewColour,
    "non-sRGB gamut mesh display colour should be derived from PCS preview colour, not copied from source cube RGB");

  options.gridPointsPerAxis = 1;
  ocl::coloragent::ProfileGamutMesh invalidMesh;
  expect(
    ocl::coloragent::buildProfileGamutMesh(std::span<const std::uint8_t>(srgb), options, invalidMesh).code ==
      ocl::coloragent::IccProfileStatusCode::samplingPolicyOutOfRange,
    "profile gamut mesh should reject grid below two samples"
  );

  options.gridPointsPerAxis = ocl::coloragent::kMaxIccRegularGridPointsPerChannel + 1;
  expect(
    ocl::coloragent::buildProfileGamutMesh(std::span<const std::uint8_t>(srgb), options, invalidMesh).code ==
      ocl::coloragent::IccProfileStatusCode::samplingPolicyOutOfRange,
    "profile gamut mesh should reject grid above maximum samples"
  );
}

void exposesGeneratedProfileCAbi() {
  ocl_coloragent_icc_sampling_policy sampling{};
  expect(
    ocl_coloragent_default_icc_comparison_sampling_policy(&sampling) ==
      OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should expose default comparison sampling"
  );
  expect(sampling.carrier_range_policy == OCL_COLORAGENT_ICC_CARRIER_BOUNDED_D50_XYZ_CLIP,
    "ColorAgent C ABI should expose explicit default ICC carrier policy");
  expect(
    sampling.kind == OCL_COLORAGENT_ICC_SAMPLING_POLICY_REGULAR_RGB_GRID,
    "ColorAgent C ABI default comparison sampling should be a regular grid"
  );

  ocl_coloragent_matrix_trc_rgb_profile source{};
  source.rgb_to_d50_xyz[0][0] = 1.0f;
  source.rgb_to_d50_xyz[1][1] = 1.0f;
  source.rgb_to_d50_xyz[2][2] = 1.0f;

  std::size_t written = 0;
  std::size_t identityWritten = 0;
  expect(
    ocl_coloragent_write_matrix_trc_rgb_profile_icc_artifact(
      &source,
      nullptr,
      0,
      &written,
      nullptr,
      0,
      &identityWritten
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should size matrix/TRC artifacts"
  );
  expect(written > 132, "ColorAgent C ABI should report matrix/TRC artifact bytes");
  expect(identityWritten > 4, "ColorAgent C ABI should report matrix/TRC artifact identity");

  std::vector<std::uint8_t> profile(written);
  std::vector<char> identity(identityWritten + 1);
  expect(
    ocl_coloragent_write_matrix_trc_rgb_profile_icc_artifact(
      &source,
      profile.data(),
      profile.size(),
      &written,
      identity.data(),
      identity.size(),
      &identityWritten
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should write matrix/TRC artifacts"
  );
  expect(std::string(identity.data()).rfind("icc-", 0) == 0, "ColorAgent C ABI should write ICC identities");

  ocl_coloragent* agent = nullptr;
  expect(ocl_coloragent_new(&agent) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should allocate agent for gamut mesh");
  ocl_coloragent_profile* validated = nullptr;
  expect(
    ocl_coloragent_profile_validate(agent, profile.data(), profile.size(), &validated) ==
      OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should validate generated profile for gamut mesh"
  );
  ocl_coloragent_profile_gamut_options gamutOptions{
    OCL_COLORAGENT_PROFILE_GAMUT_YUV,
    4
  };
  ocl_coloragent_profile_gamut_mesh_info meshInfo{};
  expect(
    ocl_coloragent_profile_build_gamut_mesh(
      validated,
      gamutOptions,
      &meshInfo,
      nullptr,
      0,
      nullptr,
      0,
      nullptr,
      0
    ) == OCL_COLORAGENT_ICC_PROFILE_OUTPUT_BUFFER_TOO_SMALL,
    "ColorAgent C ABI should size profile gamut mesh"
  );
  expect(meshInfo.vertex_count == 6 * 4 * 4, "ColorAgent C ABI should report gamut vertex count");
  expect(meshInfo.triangle_count == 6 * 3 * 3 * 2, "ColorAgent C ABI should report gamut triangle count");
  expect(meshInfo.outline_segment_count == 6 * 4 * 3,
    "ColorAgent C ABI should report gamut outline segment count");
  std::vector<ocl_coloragent_profile_gamut_vertex> vertices(meshInfo.vertex_count);
  std::vector<ocl_coloragent_profile_gamut_triangle> triangles(meshInfo.triangle_count);
  std::vector<ocl_coloragent_profile_gamut_line_segment> outlineSegments(meshInfo.outline_segment_count);
  expect(
    ocl_coloragent_profile_build_gamut_mesh(
      validated,
      gamutOptions,
      &meshInfo,
      vertices.data(),
      vertices.size(),
      triangles.data(),
      triangles.size(),
      outlineSegments.data(),
      outlineSegments.size()
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should write profile gamut mesh"
  );
  expect(meshInfo.coordinate_space == OCL_COLORAGENT_PROFILE_GAMUT_YUV,
    "ColorAgent C ABI should preserve gamut coordinate space");
  expect(meshInfo.bounds.minimum.x <= meshInfo.bounds.maximum.x,
    "ColorAgent C ABI should expose gamut bounds");
  expect(vertices.front().source_r == 0.0 && vertices.front().source_g == 0.0 && vertices.front().source_b == 0.0,
    "ColorAgent C ABI gamut vertex should expose source RGB cube coordinates");
  expect(vertices.back().display_r >= 0.0 && vertices.back().display_r <= 1.0,
    "ColorAgent C ABI gamut vertex should expose explicit display RGB");
  expect(triangles.back().c < vertices.size(), "ColorAgent C ABI gamut triangles should reference vertices");
  expect(outlineSegments.back().b < vertices.size(),
    "ColorAgent C ABI gamut outline segments should reference vertices");
  ocl_coloragent_profile_free(validated);
  ocl_coloragent_free(agent);
}

void reportsColorAgentCAbiVersions() {
  expect(
    std::string(ocl_coloragent_contract_version()) == "coloragent-contract@0",
    "ColorAgent C ABI should report the contract version"
  );
  expect(
    std::string(ocl_coloragent_implementation_version()) == "ocl-coloragent-native@0.1.0",
    "ColorAgent C ABI should report the implementation version"
  );
}

void exposesPreparedPresentationDestinationCAbi() {
  ocl_coloragent* agent = nullptr;
  expect(
    ocl_coloragent_new(&agent) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent prepared presentation destination C ABI should allocate an agent"
  );

  ocl::coloragent::MatrixTrcRgbProfile source{};
  source.rgbToD50Xyz[0][0] = 1.0f;
  source.rgbToD50Xyz[1][1] = 1.0f;
  source.rgbToD50Xyz[2][2] = 1.0f;
  ocl::coloragent::IccProfileArtifact artifact;
  expect(
    ocl::coloragent::writeMatrixTrcRgbProfileIccArtifact(source, artifact).ok(),
    "ColorAgent prepared presentation destination fixture should write an unnamed ICC profile"
  );
  const ocl::coloragent::ColorSpace expectedColorSpace{
    ocl::coloragent::characterizeIccProfile(artifact.normalizedBytes)
  };
  const auto expectedCbor =
    ocl::coloragent::encodeColorSpaceCbor(expectedColorSpace);
  const std::string expectedColorSpaceIdentity =
    ocl::coloragent::colorSpaceIdentity(expectedColorSpace);

  auto prepare = [&](const char* observationId,
                     const std::vector<std::uint8_t>& bytes,
                     const char* layerRole = "layer-content",
                     const char* layerProvenance = "darwin.layer-content",
                     const char* physicalRole = "physical-display",
                     const char* physicalProvenance = "darwin.physical-display",
                     const char* outputRepresentation = "rgba8unorm",
                     const char* outputRange = "standard-dynamic-range",
                     std::uint32_t renderingIntent = OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
                     std::uint32_t blackPointCompensation = 0) {
    ocl_coloragent_prepared_presentation_destination* prepared = nullptr;
    expect(
      ocl_coloragent_prepare_presentation_destination_from_icc(
        agent,
        observationId,
        bytes.data(),
        bytes.size(),
        layerRole,
        layerProvenance,
        physicalRole,
        physicalProvenance,
        outputRepresentation,
        outputRange,
        renderingIntent,
        blackPointCompensation,
        &prepared
      ) == OCL_COLORAGENT_ICC_PROFILE_OK,
      "ColorAgent prepared presentation destination should validate exact ICC presentation facts"
    );
    expect(prepared != nullptr,
      "ColorAgent prepared presentation destination C ABI should return an owned result handle");
    return prepared;
  };

  ocl_coloragent_prepared_presentation_destination* destination = nullptr;
  destination = prepare("destination-observation-1", artifact.normalizedBytes);

  ocl_coloragent_prepared_presentation_destination_view view{};
  expect(
    ocl_coloragent_prepared_presentation_destination_borrow_view(destination, &view) ==
      OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent prepared presentation destination C ABI should expose a borrowed immutable view"
  );
  expect(std::string(view.destination_observation_id) == "destination-observation-1",
    "prepared presentation destination view should preserve source observation qualification");
  expect(std::string(view.destination_identity).rfind("cpd-", 0) == 0,
    "prepared presentation destination view should expose ColorAgent destination identity");
  expect(std::string(view.output_representation) == "rgba8unorm" &&
      std::string(view.output_range) == "standard-dynamic-range" &&
      view.rendering_intent == OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC &&
      view.black_point_compensation == 0,
    "prepared presentation destination view should preserve output policy");
  expect(std::string(view.layer_content.role) == "layer-content" &&
      std::string(view.physical_display.role) == "physical-display",
    "prepared presentation destination view should expose owner binding roles");
  expect(std::string(view.layer_content.provenance) == "darwin.layer-content" &&
      std::string(view.physical_display.provenance) == "darwin.physical-display",
    "prepared presentation destination view should expose owner binding provenance");
  expect(std::string(view.layer_content.binding_identity).rfind("cpb-", 0) == 0 &&
      std::string(view.physical_display.binding_identity).rfind("cpb-", 0) == 0 &&
      std::string(view.layer_content.binding_identity) !=
        std::string(view.physical_display.binding_identity),
    "distinct role/provenance bindings should receive distinct owner binding identities");
  expect(std::string(view.layer_content.material_identity) == artifact.identity &&
      std::string(view.physical_display.material_identity) == artifact.identity,
    "prepared presentation destination view should preserve normalized ICC material identity");
  expect(view.layer_content.material_bytes == view.physical_display.material_bytes &&
      view.layer_content.material_len == view.physical_display.material_len,
    "owner binding views should borrow one shared material allocation");
  expect(view.layer_content.color_space_cbor == view.physical_display.color_space_cbor &&
      view.layer_content.color_space_cbor_len == view.physical_display.color_space_cbor_len,
    "owner binding views should borrow one shared ColorSpace CBOR allocation");
  expect(view.layer_content.material_len == artifact.normalizedBytes.size(),
    "prepared presentation destination view should expose normalized ICC material size");
  expect(
    std::vector<std::uint8_t>(
      view.layer_content.material_bytes,
      view.layer_content.material_bytes + view.layer_content.material_len
    ) ==
      artifact.normalizedBytes,
    "prepared presentation destination borrowed material should match owner-normalized ICC bytes"
  );
  expect(std::string(view.layer_content.color_space_identity) == expectedColorSpaceIdentity &&
      std::string(view.physical_display.color_space_identity) == expectedColorSpaceIdentity,
    "prepared presentation destination view should expose owner ColorSpace identity");
  expect(view.layer_content.color_space_cbor_len == expectedCbor.size(),
    "prepared presentation destination view should expose deterministic ColorSpace CBOR size");
  expect(
    std::vector<std::uint8_t>(
      view.layer_content.color_space_cbor,
      view.layer_content.color_space_cbor + view.layer_content.color_space_cbor_len
    ) == expectedCbor,
    "prepared presentation destination view CBOR should match ColorAgent-owned deterministic ColorSpace"
  );
  for (std::size_t index = 0; index < 10000; ++index) {
    ocl_coloragent_prepared_presentation_destination_view repeatedBorrow{};
    expect(
      ocl_coloragent_prepared_presentation_destination_borrow_view(destination, &repeatedBorrow) ==
        OCL_COLORAGENT_ICC_PROFILE_OK,
      "repeated borrowed presentation destination views should succeed"
    );
    expect(repeatedBorrow.layer_content.material_bytes == view.layer_content.material_bytes &&
        repeatedBorrow.layer_content.color_space_cbor == view.layer_content.color_space_cbor,
      "repeated borrowed views should not rebuild or copy retained material");
  }

  ocl_coloragent_prepared_presentation_destination* sameMaterialDifferentObservation = nullptr;
  sameMaterialDifferentObservation =
    prepare("destination-observation-2", artifact.normalizedBytes);
  ocl_coloragent_prepared_presentation_destination_view sameMaterialView{};
  expect(
    ocl_coloragent_prepared_presentation_destination_borrow_view(
      sameMaterialDifferentObservation,
      &sameMaterialView
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent prepared presentation destination should expose repeated material view"
  );
  expect(std::string(sameMaterialView.destination_identity) == std::string(view.destination_identity),
    "source observation id should not participate in ColorAgent destination identity");
  expect(std::string(sameMaterialView.destination_observation_id) == "destination-observation-2",
    "source observation id should remain available as qualification");
  expect(sameMaterialView.layer_content.material_bytes != nullptr &&
      sameMaterialView.layer_content.color_space_cbor != nullptr,
    "borrowed view pointers should remain valid while the handle is retained");
  ocl_coloragent_prepared_presentation_destination_free(sameMaterialDifferentObservation);

  ocl_coloragent_prepared_presentation_destination* changedLayerProvenance =
    prepare(
      "destination-observation-4",
      artifact.normalizedBytes,
      "layer-content",
      "darwin.layer-content.changed"
    );
  ocl_coloragent_prepared_presentation_destination_view changedLayerProvenanceView{};
  expect(
    ocl_coloragent_prepared_presentation_destination_borrow_view(
      changedLayerProvenance,
      &changedLayerProvenanceView
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent prepared presentation destination should expose changed provenance view"
  );
  expect(
    std::string(changedLayerProvenanceView.layer_content.binding_identity) !=
      std::string(view.layer_content.binding_identity) &&
      std::string(changedLayerProvenanceView.destination_identity) !=
        std::string(view.destination_identity),
    "role/provenance binding changes should change ColorAgent destination identity"
  );
  ocl_coloragent_prepared_presentation_destination_free(changedLayerProvenance);

  ocl_coloragent_prepared_presentation_destination* changedOutputPolicy =
    prepare(
      "destination-observation-5",
      artifact.normalizedBytes,
      "layer-content",
      "darwin.layer-content",
      "physical-display",
      "darwin.physical-display",
      "rgba16float",
      "extended-dynamic-range",
      OCL_COLORAGENT_RENDERING_INTENT_PERCEPTUAL,
      1
    );
  ocl_coloragent_prepared_presentation_destination_view changedOutputPolicyView{};
  expect(
    ocl_coloragent_prepared_presentation_destination_borrow_view(
      changedOutputPolicy,
      &changedOutputPolicyView
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent prepared presentation destination should expose changed output policy view"
  );
  expect(std::string(changedOutputPolicyView.destination_identity) != std::string(view.destination_identity),
    "output policy changes should change ColorAgent destination identity");
  ocl_coloragent_prepared_presentation_destination_free(changedOutputPolicy);

  ocl::coloragent::MatrixTrcRgbProfile changedSource = source;
  changedSource.rgbToD50Xyz[0][0] = 0.5f;
  ocl::coloragent::IccProfileArtifact changedArtifact;
  expect(
    ocl::coloragent::writeMatrixTrcRgbProfileIccArtifact(changedSource, changedArtifact).ok(),
    "ColorAgent prepared presentation destination fixture should write a changed ICC profile"
  );
  ocl_coloragent_prepared_presentation_destination* changedDestination = nullptr;
  changedDestination = prepare("destination-observation-3", changedArtifact.normalizedBytes);
  ocl_coloragent_prepared_presentation_destination_view changedView{};
  expect(
    ocl_coloragent_prepared_presentation_destination_borrow_view(changedDestination, &changedView) ==
      OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent prepared presentation destination should expose changed material view"
  );
  expect(std::string(changedView.layer_content.material_identity) !=
      std::string(view.layer_content.material_identity),
    "changed ICC material should change material identity");
  expect(std::string(changedView.destination_identity) != std::string(view.destination_identity),
    "changed ICC material should change ColorAgent destination identity");
  ocl_coloragent_prepared_presentation_destination_free(changedDestination);

  ocl_coloragent_prepared_presentation_destination_free(destination);

  ocl_coloragent_prepared_presentation_destination* malformed =
    reinterpret_cast<ocl_coloragent_prepared_presentation_destination*>(0x1);
  std::array<std::uint8_t, 16> invalid{};
  expect(
    ocl_coloragent_prepare_presentation_destination_from_icc(
      agent,
      "destination-observation-bad",
      invalid.data(),
      invalid.size(),
      "layer-content",
      "darwin.layer-content",
      "physical-display",
      "darwin.physical-display",
      "rgba8unorm",
      "standard-dynamic-range",
      OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
      0,
      &malformed
    ) ==
      OCL_COLORAGENT_ICC_PROFILE_WRITER_FAILURE,
    "ColorAgent prepared presentation destination C ABI should fail malformed ICC input"
  );
  expect(malformed == nullptr,
    "ColorAgent prepared presentation destination C ABI should clear malformed output handles");
  expect(
    ocl_coloragent_prepare_presentation_destination_from_icc(
      agent,
      "destination-observation-empty",
      nullptr,
      0,
      "layer-content",
      "darwin.layer-content",
      "physical-display",
      "darwin.physical-display",
      "rgba8unorm",
      "standard-dynamic-range",
      OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
      0,
      &malformed
    ) == OCL_COLORAGENT_ICC_PROFILE_NULL_POINTER,
    "ColorAgent prepared presentation destination C ABI should fail empty ICC input"
  );
  std::vector<std::uint8_t> oversized(
    static_cast<std::size_t>(OCL_COLORAGENT_PREPARED_PRESENTATION_DESTINATION_MAX_ICC_BYTES) + 1
  );
  expect(
    ocl_coloragent_prepare_presentation_destination_from_icc(
      agent,
      "destination-observation-oversized",
      oversized.data(),
      oversized.size(),
      "layer-content",
      "darwin.layer-content",
      "physical-display",
      "darwin.physical-display",
      "rgba8unorm",
      "standard-dynamic-range",
      OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
      0,
      &malformed
    ) == OCL_COLORAGENT_ICC_PROFILE_INVALID_SAMPLE,
    "ColorAgent prepared presentation destination C ABI should reject oversized ICC input before parsing"
  );
  expect(malformed == nullptr,
    "ColorAgent prepared presentation destination C ABI should clear oversized output handles");
  ocl_coloragent_free(agent);
}

void exposesOpaqueTransformCAbi() {
  ocl_coloragent* agent = nullptr;
  expect(
    ocl_coloragent_new(&agent) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should allocate an agent"
  );
  expect(agent != nullptr, "ColorAgent C ABI should return an agent handle");

  const std::vector<std::uint8_t> srgb = ocl::coloragent::srgbProfileIcc();
  ocl_coloragent_profile* profile = nullptr;
  expect(
    ocl_coloragent_profile_validate(agent, srgb.data(), srgb.size(), &profile) ==
      OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should validate a profile handle"
  );
  expect(profile != nullptr, "ColorAgent C ABI should return a profile handle");
  expect(
    cString([&](char* output, std::size_t outputLen) {
      return ocl_coloragent_profile_identity(profile, output, outputLen);
    }) == "icc-3sJzRao8ySW6TFeth",
    "ColorAgent C ABI profile handle should expose identity"
  );
  expect(
    ocl_coloragent_profile_byte_len(profile) == srgb.size(),
    "ColorAgent C ABI profile handle should expose normalized byte length"
  );
  std::vector<std::uint8_t> copied(srgb.size());
  expect(
    ocl_coloragent_profile_copy_bytes(profile, copied.data(), copied.size()) ==
      OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI profile handle should copy normalized bytes"
  );
  expect(copied == srgb, "ColorAgent C ABI profile handle copied bytes should match source");

  const std::vector<std::uint8_t> srgbLinear = ocl::coloragent::srgbLinearProfileIcc();
  ocl_coloragent_profile* linearProfile = nullptr;
  expect(
    ocl_coloragent_profile_validate(agent, srgbLinear.data(), srgbLinear.size(), &linearProfile) ==
      OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should validate a linear sRGB profile handle"
  );
  expect(linearProfile != nullptr, "ColorAgent C ABI should return a linear sRGB profile handle");

  ocl_coloragent_profile_inspection inspection{};
  expect(
    ocl_coloragent_profile_inspect(profile, &inspection) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI profile handle should expose inspection facts"
  );
  expect(inspection.version_raw == 0x04400000, "ColorAgent C ABI profile inspection should expose version");
  expect(inspection.created_year == 2026 && inspection.created_month == 8 && inspection.created_day == 11,
    "ColorAgent C ABI profile inspection should expose creation date");
  expect(inspection.is_rgb == 1, "ColorAgent C ABI profile inspection should report RGB profiles");
  expect(inspection.is_gray == 0, "ColorAgent C ABI profile inspection should report non-gray RGB profiles");
  expect(inspection.has_matrix_rgb == 1, "ColorAgent C ABI profile inspection should report matrix RGB shape");
  expect(inspection.has_shared_rgb_trc == 1, "ColorAgent C ABI profile inspection should report shared RGB TRC");
  expect(inspection.has_chromatic_adaptation == 1,
    "ColorAgent C ABI profile inspection should report chromatic adaptation");
  expect(inspection.tag_count == 10, "ColorAgent C ABI profile inspection should expose tag count");
  expect(
    cString([&](char* output, std::size_t outputLen) {
      return ocl_coloragent_profile_class(profile, output, outputLen);
    }) == "mntr",
    "ColorAgent C ABI profile inspection should expose profile class"
  );
  expect(
    cString([&](char* output, std::size_t outputLen) {
      return ocl_coloragent_profile_preferred_cmm(profile, output, outputLen);
    }) == "OCL ",
    "ColorAgent C ABI profile inspection should expose preferred CMM"
  );
  expect(
    cString([&](char* output, std::size_t outputLen) {
      return ocl_coloragent_profile_color_space(profile, output, outputLen);
    }) == "RGB ",
    "ColorAgent C ABI profile inspection should expose data color space"
  );
  expect(
    cString([&](char* output, std::size_t outputLen) {
      return ocl_coloragent_profile_pcs(profile, output, outputLen);
    }) == "XYZ ",
    "ColorAgent C ABI profile inspection should expose PCS"
  );
  expect(
    cString([&](char* output, std::size_t outputLen) {
      return ocl_coloragent_profile_manufacturer(profile, output, outputLen);
    }) == "OCL ",
    "ColorAgent C ABI profile inspection should expose manufacturer"
  );
  expect(
    cString([&](char* output, std::size_t outputLen) {
      return ocl_coloragent_profile_model(profile, output, outputLen);
    }) == "SRGB",
    "ColorAgent C ABI profile inspection should expose model"
  );
  expect(
    cString([&](char* output, std::size_t outputLen) {
      return ocl_coloragent_profile_creator(profile, output, outputLen);
    }) == "OCL ",
    "ColorAgent C ABI profile inspection should expose creator"
  );
  expect(
    cString([&](char* output, std::size_t outputLen) {
      return ocl_coloragent_profile_description(profile, output, outputLen);
    }) == "OCL sRGB v1",
    "ColorAgent C ABI profile inspection should expose profile description"
  );
  expect(
    cString([&](char* output, std::size_t outputLen) {
      return ocl_coloragent_profile_copyright(profile, output, outputLen);
    }).rfind("Generated by OCL.", 0) == 0,
    "ColorAgent C ABI profile inspection should expose cprt text"
  );
  ocl_coloragent_profile_recognition recognition{};
  expect(
    ocl_coloragent_profile_recognition_flags(profile, &recognition) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI profile handle should expose recognition facts"
  );
  expect(recognition.recognized == 1, "ColorAgent C ABI profile recognition should report recognized profiles");
  expect(recognition.exact_manifest_match == 0,
    "ColorAgent C ABI profile recognition should not claim registry-backed exact matches");
  expect(recognition.structural_match == 1,
    "ColorAgent C ABI profile recognition should report structural matches");
  expect(
    cString([&](char* output, std::size_t outputLen) {
      return ocl_coloragent_profile_recognized_token(profile, output, outputLen);
    }) == "srgb",
    "ColorAgent C ABI profile recognition should expose the recognized token"
  );

  const char* bands[] = { "R", "G", "B" };
  const ocl_coloragent_color_frame_format format{
    1,
    1,
    8,
    OCL_COLORAGENT_SAMPLE_STORAGE_U8,
    bands,
    3
  };
  ocl_coloragent_transform* transform = nullptr;
  const std::string targetProfile(ocl::coloragent::kRec2020LinearProfile);
  const ocl_coloragent_transform_compile_options transformOptions{
    OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
    0,
    targetProfile.c_str(),
    OCL_COLORAGENT_TRANSFER_ENCODING_LINEAR,
    OCL_COLORAGENT_CHANNEL_LAYOUT_RGB,
    OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_F64
  };
  expect(
    ocl_coloragent_transform_compile_with_options(
      agent,
      &format,
      profile,
      transformOptions,
      &transform
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should compile a transform handle with explicit options"
  );
  expect(transform != nullptr, "ColorAgent C ABI should return a transform handle");
  expect(
    cString([&](char* output, std::size_t outputLen) {
      return ocl_coloragent_transform_profile(transform, output, outputLen);
    }) == targetProfile,
    "ColorAgent C ABI transform handle should expose target profile"
  );
  const std::string identityInput = cString([&](char* output, std::size_t outputLen) {
    return ocl_coloragent_transform_identity_input(transform, output, outputLen);
  });
  expect(identityInput.find("evidence") == std::string::npos,
    "ColorAgent C ABI transform identity input should not include ingress evidence");
  expect(identityInput.find("source_profile=icc-3sJzRao8ySW6TFeth") != std::string::npos,
    "ColorAgent C ABI transform identity input should include source profile identity");
  expect(identityInput.find("destination_profile=rec2020@linear") != std::string::npos,
    "ColorAgent C ABI transform identity input should include destination profile");
  expect(identityInput.find("destination_encoding=linear") != std::string::npos,
    "ColorAgent C ABI transform identity input should include destination encoding");
  expect(identityInput.find("destination_channels=rgb") != std::string::npos,
    "ColorAgent C ABI transform identity input should include destination channel layout");
  expect(identityInput.find("destination_storage=f64") != std::string::npos,
    "ColorAgent C ABI transform identity input should include destination sample storage");
  expect(identityInput.find("rendering_intent=relative-colorimetric") != std::string::npos,
    "ColorAgent C ABI transform identity input should include rendering intent");
  expect(identityInput.find("black_point_compensation=false") != std::string::npos,
    "ColorAgent C ABI transform identity input should include BPC policy");
  expect(identityInput.find("executor=") == std::string::npos,
    "ColorAgent transform identity input should not include executor identity");

  std::uint32_t recognized = 0;
  std::uint32_t required = 0;
  std::uint32_t available = 0;
  expect(
    ocl_coloragent_transform_flags(transform, &recognized, &required, &available) ==
      OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI transform handle should expose flags"
  );
  expect(recognized == 1, "ColorAgent C ABI transform should recognize source profile");
  expect(required == 1, "ColorAgent C ABI transform should require work for explicit ICC");
  expect(available == 1, "ColorAgent C ABI transform should be executable");
  const std::string programIdentity = cString([&](char* output, std::size_t outputLen) {
    return ocl_coloragent_transform_program_identity(transform, output, outputLen);
  });
  expect(programIdentity.rfind("tpg-", 0) == 0, "ColorAgent C ABI transform should expose TransformProgram identity");
  const std::string serializedProgram = cString([&](char* output, std::size_t outputLen) {
    return ocl_coloragent_transform_program_serialized(transform, output, outputLen);
  });
  expect(serializedProgram.find("program_kind=matrix-shaper-rgb") != std::string::npos,
    "ColorAgent C ABI transform should expose serialized TransformProgram");
  expect(ocl_coloragent_transform_program_operation_count(transform) == 4,
    "ColorAgent C ABI transform should expose TransformProgram operation count");
  expect(
    ocl_coloragent_transform_program_operation_kind_at(transform, 0) ==
      OCL_COLORAGENT_TRANSFORM_PROGRAM_OPERATION_INPUT_TRANSFER_CURVES,
    "ColorAgent C ABI transform should expose TransformProgram operation kind"
  );
  expect(
    ocl_coloragent_transform_program_operation_kind_at(transform, 99) ==
      OCL_COLORAGENT_TRANSFORM_PROGRAM_OPERATION_UNKNOWN,
    "ColorAgent C ABI transform should reject out-of-range TransformProgram operation indexes"
  );
  ocl_coloragent_transform_program_info programInfo{};
  expect(
    ocl_coloragent_transform_program_describe(transform, &programInfo) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI transform should expose structured TransformProgram facts"
  );
  expect(programInfo.kind == OCL_COLORAGENT_TRANSFORM_PROGRAM_MATRIX_SHAPER_RGB,
    "ColorAgent C ABI structured TransformProgram should report matrix-shaper RGB kind");
  expect(programInfo.destination_transfer_encoding == OCL_COLORAGENT_TRANSFER_ENCODING_LINEAR,
    "ColorAgent C ABI structured TransformProgram should report destination transfer");
  expect(programInfo.destination_channel_layout == OCL_COLORAGENT_CHANNEL_LAYOUT_RGB,
    "ColorAgent C ABI structured TransformProgram should report destination channels");
  expect(programInfo.destination_sample_storage == OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_F64,
    "ColorAgent C ABI structured TransformProgram should report destination storage");
  expect(programInfo.rendering_intent == OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
    "ColorAgent C ABI structured TransformProgram should report rendering intent");
  expect(programInfo.black_point_compensation == 0,
    "ColorAgent C ABI structured TransformProgram should report BPC");
  expect(programInfo.operation_count == 4,
    "ColorAgent C ABI structured TransformProgram should report operation count");
  ocl_coloragent_transform_program_operation_info curvesInfo{};
  expect(
    ocl_coloragent_transform_program_operation_info_at(transform, 0, &curvesInfo) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should expose structured curve operation"
  );
  expect(curvesInfo.kind == OCL_COLORAGENT_TRANSFORM_PROGRAM_OPERATION_INPUT_TRANSFER_CURVES,
    "ColorAgent C ABI structured operation should report curve operation kind");
  expect(curvesInfo.input_channel_layout == OCL_COLORAGENT_CHANNEL_LAYOUT_RGB &&
      curvesInfo.output_channel_layout == OCL_COLORAGENT_CHANNEL_LAYOUT_RGB &&
      curvesInfo.input_channel_count == 3 &&
      curvesInfo.output_channel_count == 3,
    "ColorAgent C ABI structured curve operation should expose its RGB-to-RGB stage contract");
  expect(curvesInfo.curves[0].kind == OCL_COLORAGENT_PROFILE_TRANSFER_PARAMETRIC_4,
    "ColorAgent C ABI structured curve operation should expose parametric sRGB curve");
  expect(curvesInfo.curves[0].parameter_count == 7,
    "ColorAgent C ABI structured curve operation should expose parametric parameter count");
  expectClose(curvesInfo.curves[0].parameters[0], 2.399993896, 0.00000001,
    "ColorAgent C ABI structured curve operation should expose sRGB gamma parameter");
  ocl_coloragent_transform_program_operation_info sourceMatrixInfo{};
  expect(
    ocl_coloragent_transform_program_operation_info_at(transform, 1, &sourceMatrixInfo) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should expose structured source matrix operation"
  );
  expect(sourceMatrixInfo.kind == OCL_COLORAGENT_TRANSFORM_PROGRAM_OPERATION_SOURCE_TO_PCS_D50_MATRIX,
    "ColorAgent C ABI structured operation should report source matrix operation kind");
  expect(sourceMatrixInfo.input_channel_layout == OCL_COLORAGENT_CHANNEL_LAYOUT_RGB &&
      sourceMatrixInfo.output_channel_layout == OCL_COLORAGENT_CHANNEL_LAYOUT_XYZ &&
      sourceMatrixInfo.input_channel_count == 3 &&
      sourceMatrixInfo.output_channel_count == 3,
    "ColorAgent C ABI structured source matrix should expose RGB-to-PCS-XYZ contract");
  expectClose(sourceMatrixInfo.matrix.values[0], 0.436080932617, 0.000000000001,
    "ColorAgent C ABI structured source matrix should expose red X");
  ocl_coloragent_transform_program_operation_info destinationMatrixInfo{};
  expect(
    ocl_coloragent_transform_program_operation_info_at(transform, 2, &destinationMatrixInfo) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should expose structured destination matrix operation"
  );
  expect(destinationMatrixInfo.kind == OCL_COLORAGENT_TRANSFORM_PROGRAM_OPERATION_PCS_D50_TO_DESTINATION_MATRIX,
    "ColorAgent C ABI structured operation should report destination matrix operation kind");
  expect(destinationMatrixInfo.input_channel_layout == OCL_COLORAGENT_CHANNEL_LAYOUT_XYZ &&
      destinationMatrixInfo.output_channel_layout == OCL_COLORAGENT_CHANNEL_LAYOUT_RGB &&
      destinationMatrixInfo.input_channel_count == 3 &&
      destinationMatrixInfo.output_channel_count == 3,
    "ColorAgent C ABI structured destination matrix should expose PCS-XYZ-to-RGB contract");
  expectClose(destinationMatrixInfo.matrix.values[0], 1.6473157155, 0.000000000001,
    "ColorAgent C ABI structured destination matrix should expose first matrix term");
  ocl_coloragent_transform_program_operation_info outputEncodingInfo{};
  expect(
    ocl_coloragent_transform_program_operation_info_at(transform, 3, &outputEncodingInfo) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should expose structured output operation"
  );
  expect(outputEncodingInfo.kind == OCL_COLORAGENT_TRANSFORM_PROGRAM_OPERATION_OUTPUT_ENCODING,
    "ColorAgent C ABI structured operation should report output operation kind");
  expect(outputEncodingInfo.transfer_encoding == OCL_COLORAGENT_TRANSFER_ENCODING_LINEAR,
    "ColorAgent C ABI structured output operation should report linear transfer");
  expect(outputEncodingInfo.transfer_function == OCL_COLORAGENT_TRANSFORM_PROGRAM_TRANSFER_FUNCTION_LINEAR,
    "ColorAgent C ABI structured output operation should report linear transfer function");

  ocl_coloragent_execution_policy executionPolicy{};
  expect(
    ocl_coloragent_transform_default_execution_policy(&executionPolicy) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should expose a default execution policy"
  );
  expect(executionPolicy.executor == OCL_COLORAGENT_EXECUTION_EXECUTOR_SCALAR_CPU,
    "ColorAgent C ABI default policy should choose scalar CPU on hwsbox");
  ocl_coloragent_execution_report_info executionReport{};
  expect(
    ocl_coloragent_transform_prepare_execution_report(transform, executionPolicy, &executionReport) ==
      OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should prepare an execution report"
  );
  expect(executionReport.status == OCL_COLORAGENT_EXECUTION_STATUS_OK,
    "ColorAgent C ABI execution report should mark scalar CPU reference as available");
  expect(executionReport.executor == OCL_COLORAGENT_EXECUTION_EXECUTOR_SCALAR_CPU,
    "ColorAgent C ABI execution report should identify scalar CPU");
  expect(executionReport.conformance == OCL_COLORAGENT_EXECUTION_CONFORMANCE_REFERENCE,
    "ColorAgent C ABI execution report should identify reference conformance");
  expect(executionReport.durable_rendering_eligible == 1,
    "ColorAgent C ABI execution report should mark reference execution durable-rendering eligible");

  ocl_coloragent_callable_fragment* fragment = nullptr;
  expect(
    ocl_coloragent_transform_generate_metal_callable_fragment(transform, executionPolicy, &fragment) ==
      OCL_COLORAGENT_CALLABLE_GENERATION_OK,
    "ColorAgent C ABI should generate a Metal callable fragment from a transform"
  );
  expect(fragment != nullptr, "ColorAgent C ABI callable fragment generation should return a handle");
  ocl_coloragent_callable_fragment_info fragmentInfo{};
  expect(
    ocl_coloragent_callable_fragment_describe(fragment, &fragmentInfo) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should describe callable fragments"
  );
  expect(fragmentInfo.target == OCL_COLORAGENT_CALLABLE_FRAGMENT_TARGET_METAL,
    "ColorAgent C ABI callable fragment should report its target");
  expect(fragmentInfo.input_domain == OCL_COLORAGENT_COLOR_PROGRAM_DOMAIN_RESOLVED_ENCODED_RGB,
    "ColorAgent C ABI callable fragment should report its input domain");
  expect(fragmentInfo.output_domain == OCL_COLORAGENT_COLOR_PROGRAM_DOMAIN_RESOLVED_LINEAR_RGB,
    "ColorAgent C ABI callable fragment should report its output domain");
  expect(fragmentInfo.input_value_kind == OCL_COLORAGENT_COLOR_PROGRAM_VALUE_COLOR_TRIPLET &&
      fragmentInfo.output_value_kind == OCL_COLORAGENT_COLOR_PROGRAM_VALUE_COLOR_TRIPLET,
    "ColorAgent C ABI callable fragment should report the float3 value ABI");
  expect(fragmentInfo.resource_count == 0,
    "matrix/TRC C ABI callable fragment should not require symbolic resources");
  expect(fragmentInfo.parameter_count == 0 &&
      fragmentInfo.parameter_byte_length == sizeof(std::uint32_t) &&
      fragmentInfo.parameter_alignment == alignof(std::uint32_t) &&
      fragmentInfo.runtime_context_byte_length == sizeof(std::uint32_t) &&
      fragmentInfo.runtime_context_alignment == alignof(std::uint32_t),
    "ColorAgent C ABI callable fragment should report constructible parameter and context blocks");
  const std::string fragmentIdentity = cString([&](char* output, std::size_t outputLen) {
    return ocl_coloragent_callable_fragment_identity(fragment, output, outputLen);
  });
  const std::string fragmentSourceIdentity = cString([&](char* output, std::size_t outputLen) {
    return ocl_coloragent_callable_fragment_source_identity(fragment, output, outputLen);
  });
  const std::string fragmentSymbol = cString([&](char* output, std::size_t outputLen) {
    return ocl_coloragent_callable_fragment_callable_symbol(fragment, output, outputLen);
  });
  const std::string fragmentSource = cString([&](char* output, std::size_t outputLen) {
    return ocl_coloragent_callable_fragment_source(fragment, output, outputLen);
  });
  expect(fragmentIdentity.rfind("cff-", 0) == 0,
    "ColorAgent C ABI callable fragment should expose a fragment identity");
  expect(fragmentSourceIdentity.rfind("cfs-", 0) == 0,
    "ColorAgent C ABI callable fragment should expose a source identity");
  expect(fragmentSymbol.rfind("ocl_ca_fragment_", 0) == 0,
    "ColorAgent C ABI callable fragment should expose a callable symbol");
  expect(fragmentSource.find("float3 " + fragmentSymbol + "(float3 input") != std::string::npos,
    "ColorAgent C ABI callable fragment should expose colour-local Metal source");
  expect(fragmentSource.find("[[buffer(") == std::string::npos &&
      fragmentSource.find("threadgroup") == std::string::npos &&
      fragmentSource.find("kernel ") == std::string::npos,
    "ColorAgent C ABI callable fragment should not assign bindings, threadgroups or dispatch entry points");
  const std::string capability0 = cString([&](char* output, std::size_t outputLen) {
    return ocl_coloragent_callable_fragment_required_target_capability_at(fragment, 0, output, outputLen);
  });
  expect(!capability0.empty(),
    "ColorAgent C ABI callable fragment should expose symbolic target capabilities");
  ocl_coloragent_callable_fragment_free(fragment);
  ocl_coloragent_execution_policy unsupportedCallablePolicy = executionPolicy;
  unsupportedCallablePolicy.executor = OCL_COLORAGENT_EXECUTION_EXECUTOR_GPU;
  ocl_coloragent_callable_fragment* unsupportedTargetFragment = nullptr;
  expect(
    ocl_coloragent_transform_generate_metal_callable_fragment(
      transform,
      unsupportedCallablePolicy,
      &unsupportedTargetFragment
    ) == OCL_COLORAGENT_CALLABLE_GENERATION_UNSUPPORTED_TARGET,
    "ColorAgent C ABI callable generation should report unsupported target/capability separately"
  );
  expect(unsupportedTargetFragment == nullptr,
    "unsupported callable target generation should not return a fragment");

  const std::vector<std::uint8_t> lutProfileBytes = rgbA2BIcc(identityMft2A2BTag());
  ocl_coloragent_profile* lutProfile = nullptr;
  expect(
    ocl_coloragent_profile_validate(agent, lutProfileBytes.data(), lutProfileBytes.size(), &lutProfile) ==
      OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should validate a LUT RGB profile"
  );
  ocl_coloragent_transform* lutTransform = nullptr;
  expect(
    ocl_coloragent_transform_compile_with_options(
      agent,
      &format,
      lutProfile,
      ocl_coloragent_transform_compile_options{
        OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
        0,
        "srgb@linear",
        OCL_COLORAGENT_TRANSFER_ENCODING_LINEAR,
        OCL_COLORAGENT_CHANNEL_LAYOUT_RGB,
        OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_F64
      },
      &lutTransform
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should compile a LUT RGB transform"
  );
  ocl_coloragent_callable_fragment* lutFragment = nullptr;
  expect(
    ocl_coloragent_transform_generate_metal_callable_fragment(lutTransform, executionPolicy, &lutFragment) ==
      OCL_COLORAGENT_CALLABLE_GENERATION_OK,
    "ColorAgent C ABI should generate a Metal callable fragment for a LUT RGB transform"
  );
  ocl_coloragent_callable_fragment_info lutFragmentInfo{};
  expect(
    ocl_coloragent_callable_fragment_describe(lutFragment, &lutFragmentInfo) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should describe LUT callable fragments"
  );
  expect(lutFragmentInfo.resource_count >= 1,
    "LUT C ABI callable fragment should report symbolic resources");
  expect(lutFragmentInfo.parameter_byte_length == sizeof(std::uint32_t) &&
      lutFragmentInfo.parameter_alignment == alignof(std::uint32_t) &&
      lutFragmentInfo.runtime_context_byte_length == sizeof(std::uint32_t) &&
      lutFragmentInfo.runtime_context_alignment == alignof(std::uint32_t),
    "LUT C ABI callable fragment should expose fixed block sizes and alignments");
  ocl_coloragent_callable_fragment_resource_info lutResourceInfo{};
  expect(
    ocl_coloragent_callable_fragment_resource_info_at(lutFragment, 0, &lutResourceInfo) ==
      OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should expose callable fragment resource descriptors"
  );
  expect(lutResourceInfo.kind == OCL_COLORAGENT_COLOR_PROGRAM_RESOURCE_F32_BUFFER,
    "LUT C ABI callable fragment resource should be an f32 data buffer");
  expect(lutResourceInfo.value_type == OCL_COLORAGENT_COLOR_PROCESSOR_RESOURCE_VALUE_F32,
    "LUT C ABI callable fragment resource should expose f32 values");
  expect(lutResourceInfo.element_count == 3 * 3 * 3 * 3,
    "LUT C ABI callable fragment should preserve the CLUT triplet element count");
  const std::string lutResourceIdentity = cString([&](char* output, std::size_t outputLen) {
    return ocl_coloragent_callable_fragment_resource_identity_at(lutFragment, 0, output, outputLen);
  });
  const std::string lutResourceLocalName = cString([&](char* output, std::size_t outputLen) {
    return ocl_coloragent_callable_fragment_resource_local_name_at(lutFragment, 0, output, outputLen);
  });
  expect(lutResourceIdentity.rfind("crs-", 0) == 0,
    "LUT C ABI callable fragment should expose symbolic resource identities");
  expect(lutResourceLocalName == "resource0",
    "LUT C ABI callable fragment should expose fragment-local resource names");
  std::vector<std::uint8_t> lutResourcePayload(lutResourceInfo.byte_length);
  expect(
    ocl_coloragent_callable_fragment_resource_payload_at(
      lutFragment,
      0,
      lutResourcePayload.data(),
      lutResourcePayload.size()
    ) == lutResourceInfo.byte_length,
    "LUT C ABI callable fragment should expose resource payload bytes"
  );
  ocl_coloragent_callable_fragment_free(lutFragment);
  ocl_coloragent_transform_free(lutTransform);
  ocl_coloragent_profile_free(lutProfile);

  const std::string swopProfile = std::string(ocl::coloragent::kUsWebCoatedSwopProfile);
  ocl_coloragent_transform* cmykTransform = nullptr;
  expect(
    ocl_coloragent_transform_compile_with_options(
      agent,
      &format,
      profile,
      ocl_coloragent_transform_compile_options{
        OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
        0,
        swopProfile.c_str(),
        OCL_COLORAGENT_TRANSFER_ENCODING_PROFILE_ENCODED,
        OCL_COLORAGENT_CHANNEL_LAYOUT_CMYK,
        OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_U8
      },
      &cmykTransform
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should compile a CMYK output TransformProgram"
  );
  ocl_coloragent_callable_fragment* cmykFragment = nullptr;
  expect(
    ocl_coloragent_transform_generate_metal_callable_fragment(
      cmykTransform,
      executionPolicy,
      &cmykFragment
    ) == OCL_COLORAGENT_CALLABLE_GENERATION_UNSUPPORTED_TRANSFORM_TOPOLOGY,
    "ColorAgent C ABI callable generation should report unsupported transform topology separately"
  );
  expect(cmykFragment == nullptr,
    "unsupported callable topology generation should not return a fragment");
  ocl_coloragent_transform_free(cmykTransform);

  std::vector<std::uint8_t> descriptorSource = { 255, 0, 0 };
  std::array<double, 3> descriptorOutput{ -1.0, -1.0, -1.0 };
  ocl_coloragent_buffer_view descriptorSourceView{};
  descriptorSourceView.data = descriptorSource.data();
  descriptorSourceView.byte_length = descriptorSource.size();
  descriptorSourceView.pixel_stride = 3;
  descriptorSourceView.row_stride = 3;
  descriptorSourceView.width = 1;
  descriptorSourceView.height = 1;
  descriptorSourceView.format.width = 1;
  descriptorSourceView.format.height = 1;
  descriptorSourceView.format.bit_depth = 8;
  descriptorSourceView.format.sample_storage = OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_U8;
  descriptorSourceView.format.channel_layout = OCL_COLORAGENT_CHANNEL_LAYOUT_RGB;
  descriptorSourceView.resource_kind = OCL_COLORAGENT_BUFFER_RESOURCE_CPU_POINTER;
  descriptorSourceView.synchronization_owner = OCL_COLORAGENT_BUFFER_SYNCHRONIZATION_CALLER;
  descriptorSourceView.lifetime_owner = OCL_COLORAGENT_BUFFER_LIFETIME_CALLER;

  ocl_coloragent_buffer_view descriptorOutputView{};
  descriptorOutputView.data = descriptorOutput.data();
  descriptorOutputView.byte_length = sizeof(double) * descriptorOutput.size();
  descriptorOutputView.pixel_stride = sizeof(double) * 3;
  descriptorOutputView.row_stride = sizeof(double) * 3;
  descriptorOutputView.width = 1;
  descriptorOutputView.height = 1;
  descriptorOutputView.format.width = 1;
  descriptorOutputView.format.height = 1;
  descriptorOutputView.format.bit_depth = 64;
  descriptorOutputView.format.sample_storage = OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_F64;
  descriptorOutputView.format.channel_layout = OCL_COLORAGENT_CHANNEL_LAYOUT_RGB;
  descriptorOutputView.resource_kind = OCL_COLORAGENT_BUFFER_RESOURCE_CPU_POINTER;
  descriptorOutputView.synchronization_owner = OCL_COLORAGENT_BUFFER_SYNCHRONIZATION_CALLER;
  descriptorOutputView.lifetime_owner = OCL_COLORAGENT_BUFFER_LIFETIME_CALLER;

  expect(
    ocl_coloragent_transform_execute(
      transform,
      &descriptorSourceView,
      &descriptorOutputView,
      executionPolicy,
      &executionReport
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI descriptor execution should complete"
  );
  expect(executionReport.status == OCL_COLORAGENT_EXECUTION_STATUS_OK,
    "ColorAgent C ABI descriptor execution should report success");
  expect(executionReport.executor == OCL_COLORAGENT_EXECUTION_EXECUTOR_SCALAR_CPU,
    "ColorAgent C ABI descriptor execution should report scalar CPU");
  expect(descriptorOutput[0] > descriptorOutput[1] && descriptorOutput[0] > descriptorOutput[2],
    "ColorAgent C ABI descriptor execution should transform RGB samples");

  std::array<std::uint8_t, 16> regionSource{
    255, 0, 0, 0, 255, 0, 0xee, 0xee,
    0, 0, 255, 255, 255, 255, 0xee, 0xee
  };
  std::array<double, 12> regionOutput{};
  regionOutput.fill(-1.0);
  ocl_coloragent_buffer_view regionSourceView{};
  regionSourceView.data = regionSource.data();
  regionSourceView.byte_length = regionSource.size();
  regionSourceView.pixel_stride = 3;
  regionSourceView.row_stride = 8;
  regionSourceView.width = 2;
  regionSourceView.height = 2;
  regionSourceView.format.width = 2;
  regionSourceView.format.height = 2;
  regionSourceView.format.bit_depth = 8;
  regionSourceView.format.sample_storage = OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_U8;
  regionSourceView.format.channel_layout = OCL_COLORAGENT_CHANNEL_LAYOUT_RGB;
  regionSourceView.resource_kind = OCL_COLORAGENT_BUFFER_RESOURCE_CPU_POINTER;
  regionSourceView.synchronization_owner = OCL_COLORAGENT_BUFFER_SYNCHRONIZATION_CALLER;
  regionSourceView.lifetime_owner = OCL_COLORAGENT_BUFFER_LIFETIME_CALLER;
  regionSourceView.region = { 1, 1, 1, 1 };

  ocl_coloragent_buffer_view regionOutputView{};
  regionOutputView.data = regionOutput.data();
  regionOutputView.byte_length = regionOutput.size() * sizeof(double);
  regionOutputView.pixel_stride = sizeof(double) * 3;
  regionOutputView.row_stride = sizeof(double) * 6;
  regionOutputView.width = 2;
  regionOutputView.height = 2;
  regionOutputView.format.width = 2;
  regionOutputView.format.height = 2;
  regionOutputView.format.bit_depth = 64;
  regionOutputView.format.sample_storage = OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_F64;
  regionOutputView.format.channel_layout = OCL_COLORAGENT_CHANNEL_LAYOUT_RGB;
  regionOutputView.resource_kind = OCL_COLORAGENT_BUFFER_RESOURCE_CPU_POINTER;
  regionOutputView.synchronization_owner = OCL_COLORAGENT_BUFFER_SYNCHRONIZATION_CALLER;
  regionOutputView.lifetime_owner = OCL_COLORAGENT_BUFFER_LIFETIME_CALLER;
  regionOutputView.region = { 1, 1, 1, 1 };

  expect(
    ocl_coloragent_transform_execute(
      transform,
      &regionSourceView,
      &regionOutputView,
      executionPolicy,
      &executionReport
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI descriptor execution should accept BufferView regions"
  );
  expect(executionReport.status == OCL_COLORAGENT_EXECUTION_STATUS_OK,
    "ColorAgent C ABI descriptor region execution should report success");
  expect(regionOutput[0] == -1.0 && regionOutput[8] == -1.0,
    "ColorAgent C ABI descriptor region execution should preserve pixels outside the region");
  expect(regionOutput[9] > 0.9 && regionOutput[10] > 0.9 && regionOutput[11] > 0.9,
    "ColorAgent C ABI descriptor region execution should write the selected tile");

  ocl_coloragent_buffer_view externalSourceView = descriptorSourceView;
  externalSourceView.resource_kind = OCL_COLORAGENT_BUFFER_RESOURCE_EXTERNAL_RESOURCE;
  expect(
    ocl_coloragent_transform_execute(
      transform,
      &externalSourceView,
      &descriptorOutputView,
      executionPolicy,
      &executionReport
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI descriptor execution should report unsupported external resources without C ABI failure"
  );
  expect(executionReport.status == OCL_COLORAGENT_EXECUTION_STATUS_UNSUPPORTED,
    "ColorAgent C ABI descriptor execution should reject external resources on hwsbox scalar backend");

  std::array<double, 3> inPlacePixel{ 1.0, 0.0, 0.0 };
  ocl_coloragent_buffer_view inPlaceSourceView{};
  inPlaceSourceView.data = inPlacePixel.data();
  inPlaceSourceView.byte_length = inPlacePixel.size() * sizeof(double);
  inPlaceSourceView.pixel_stride = sizeof(double) * 3;
  inPlaceSourceView.row_stride = sizeof(double) * 3;
  inPlaceSourceView.width = 1;
  inPlaceSourceView.height = 1;
  inPlaceSourceView.format.width = 1;
  inPlaceSourceView.format.height = 1;
  inPlaceSourceView.format.bit_depth = 64;
  inPlaceSourceView.format.sample_storage = OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_F64;
  inPlaceSourceView.format.channel_layout = OCL_COLORAGENT_CHANNEL_LAYOUT_RGB;
  inPlaceSourceView.resource_kind = OCL_COLORAGENT_BUFFER_RESOURCE_CPU_POINTER;
  inPlaceSourceView.synchronization_owner = OCL_COLORAGENT_BUFFER_SYNCHRONIZATION_CALLER;
  inPlaceSourceView.lifetime_owner = OCL_COLORAGENT_BUFFER_LIFETIME_CALLER;
  ocl_coloragent_buffer_view inPlaceOutputView = inPlaceSourceView;
  expect(
    ocl_coloragent_transform_execute(
      transform,
      &inPlaceSourceView,
      &inPlaceOutputView,
      executionPolicy,
      &executionReport
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI descriptor execution should report in-place policy through execution status"
  );
  expect(executionReport.status == OCL_COLORAGENT_EXECUTION_STATUS_INVALID_BUFFER,
    "ColorAgent C ABI descriptor execution should reject undeclared in-place buffers");
  inPlaceSourceView.in_place_eligible = 1;
  inPlaceOutputView.in_place_eligible = 1;
  expect(
    ocl_coloragent_transform_execute(
      transform,
      &inPlaceSourceView,
      &inPlaceOutputView,
      executionPolicy,
      &executionReport
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI descriptor execution should accept declared in-place buffers"
  );
  expect(executionReport.status == OCL_COLORAGENT_EXECUTION_STATUS_OK,
    "ColorAgent C ABI descriptor execution should report successful declared in-place execution");

  executionPolicy.executor = OCL_COLORAGENT_EXECUTION_EXECUTOR_GPU;
  expect(
    ocl_coloragent_transform_prepare_execution_report(transform, executionPolicy, &executionReport) ==
      OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should report unsupported GPU policy on hwsbox"
  );
  expect(executionReport.status == OCL_COLORAGENT_EXECUTION_STATUS_UNSUPPORTED,
    "ColorAgent C ABI execution report should mark GPU unsupported on hwsbox");
  expect(executionReport.durable_rendering_eligible == 0,
    "unsupported GPU execution should not be durable-rendering eligible");

  ocl_coloragent_rgb_f64 transformed{};
  expect(
    ocl_coloragent_transform_rgb_u32(transform, 255, 0, 0, &transformed) ==
      OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI transform should execute RGB samples"
  );
  expect(transformed.r > transformed.g && transformed.r > transformed.b,
    "ColorAgent C ABI transformed red should remain red-dominant");
  expect(transformed.g > 0.0 && transformed.b > 0.0,
    "ColorAgent C ABI transformed red should not be a channel copy");
  ocl_coloragent_rgb_f64 transformedGreen{};
  expect(
    ocl_coloragent_transform_rgb_u32(transform, 0, 255, 0, &transformedGreen) ==
      OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI transform should execute green RGB samples"
  );
  ocl_coloragent_rgb_f64 transformedBlue{};
  expect(
    ocl_coloragent_transform_rgb_u32(transform, 0, 0, 255, &transformedBlue) ==
      OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI transform should execute blue RGB samples"
  );

  const std::array<std::uint8_t, 9> rgbSamples{
    255, 0, 0,
    0, 255, 0,
    0, 0, 255
  };
  std::array<double, 9> rgbOutput{};
  expect(
    ocl_coloragent_transform_rgb_u8_buffer(
      transform,
      { rgbSamples.data(), rgbSamples.size(), 3, 3 },
      { rgbOutput.data(), rgbOutput.size(), 3, 3 }
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI transform should execute RGB u8 buffers"
  );
  expectClose(rgbOutput[0], transformed.r, 0.000000000001, "RGB buffer red sample r should match scalar");
  expectClose(rgbOutput[1], transformed.g, 0.000000000001, "RGB buffer red sample g should match scalar");
  expectClose(rgbOutput[2], transformed.b, 0.000000000001, "RGB buffer red sample b should match scalar");
  expectClose(rgbOutput[3], transformedGreen.r, 0.000000000001, "RGB buffer green sample r should match scalar");
  expectClose(rgbOutput[4], transformedGreen.g, 0.000000000001, "RGB buffer green sample g should match scalar");
  expectClose(rgbOutput[5], transformedGreen.b, 0.000000000001, "RGB buffer green sample b should match scalar");
  expectClose(rgbOutput[6], transformedBlue.r, 0.000000000001, "RGB buffer blue sample r should match scalar");
  expectClose(rgbOutput[7], transformedBlue.g, 0.000000000001, "RGB buffer blue sample g should match scalar");
  expectClose(rgbOutput[8], transformedBlue.b, 0.000000000001, "RGB buffer blue sample b should match scalar");

  const std::array<std::uint8_t, 8> rgbaSamples{
    255, 0, 0, 13,
    0, 255, 0, 29
  };
  expect(
    ocl_coloragent_transform_rgba_u8_buffer(
      transform,
      { rgbaSamples.data(), rgbaSamples.size(), 4, 2 },
      { rgbOutput.data(), rgbOutput.size(), 3, 2 }
    ) == OCL_COLORAGENT_ICC_PROFILE_WRITER_FAILURE,
    "ColorAgent C ABI transform should reject RGBA-to-RGB alpha removal"
  );

  std::array<std::uint8_t, 4> rec2020DirectOutput{ 77, 77, 77, 77 };
  ocl_coloragent_transform* rec2020DirectTransform = nullptr;
  expect(
    ocl_coloragent_transform_compile_with_options(
      agent,
      &format,
      profile,
      ocl_coloragent_transform_compile_options{
        OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
        0,
        targetProfile.c_str(),
        OCL_COLORAGENT_TRANSFER_ENCODING_PROFILE_ENCODED,
        OCL_COLORAGENT_CHANNEL_LAYOUT_RGBA,
        OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_U8
      },
      &rec2020DirectTransform
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should compile a direct Rec.2020 RGBA u8 output transform"
  );
  const std::string directIdentityInput = cString([&](char* output, std::size_t outputLen) {
    return ocl_coloragent_transform_identity_input(rec2020DirectTransform, output, outputLen);
  });
  expect(directIdentityInput.find("destination_profile=rec2020@linear") != std::string::npos,
    "ColorAgent C ABI direct output identity should include destination profile");
  expect(directIdentityInput.find("destination_encoding=profile-encoded") != std::string::npos,
    "ColorAgent C ABI direct output identity should include profile-encoded destination transfer");
  expect(directIdentityInput.find("destination_channels=rgba") != std::string::npos,
    "ColorAgent C ABI direct output identity should include RGBA destination layout");
  expect(directIdentityInput.find("destination_storage=u8") != std::string::npos,
    "ColorAgent C ABI direct output identity should include u8 destination storage");
  std::uint32_t directRecognized = 0;
  std::uint32_t directRequired = 0;
  std::uint32_t directAvailable = 0;
  expect(
    ocl_coloragent_transform_flags(
      rec2020DirectTransform,
      &directRecognized,
      &directRequired,
      &directAvailable
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI direct output transform should expose flags"
  );
  expect(directAvailable == 1, "ColorAgent C ABI direct output transform should be executable");
  ocl_coloragent_transform_program_operation_info directOutputEncodingInfo{};
  expect(
    ocl_coloragent_transform_program_operation_info_at(rec2020DirectTransform, 3, &directOutputEncodingInfo) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI direct output transform should expose structured output operation"
  );
  expect(directOutputEncodingInfo.kind == OCL_COLORAGENT_TRANSFORM_PROGRAM_OPERATION_OUTPUT_ENCODING,
    "ColorAgent C ABI direct output operation should report output operation kind");
  expect(directOutputEncodingInfo.transfer_encoding == OCL_COLORAGENT_TRANSFER_ENCODING_PROFILE_ENCODED,
    "ColorAgent C ABI direct output operation should report encoded transfer");
  expect(directOutputEncodingInfo.transfer_function == OCL_COLORAGENT_TRANSFORM_PROGRAM_TRANSFER_FUNCTION_LINEAR,
    "ColorAgent C ABI direct output operation should report the destination profile transfer function");
  expect(
    ocl_coloragent_transform_rgb_u8_to_rgba_u8_buffer(
      rec2020DirectTransform,
      { rgbSamples.data(), 3, 3, 1 },
      { rec2020DirectOutput.data(), rec2020DirectOutput.size(), 4, 1 }
    ) == OCL_COLORAGENT_ICC_PROFILE_WRITER_FAILURE,
    "ColorAgent C ABI direct RGBA output should reject RGB-to-RGBA alpha addition"
  );
  expect(
    ocl_coloragent_transform_rgba_u8_to_rgba_u8_buffer(
      rec2020DirectTransform,
      { rgbaSamples.data(), 4, 4, 1 },
      { rec2020DirectOutput.data(), rec2020DirectOutput.size(), 4, 1 }
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI direct RGBA output should copy source alpha"
  );
  auto encodeLinearU8 = [](double value) {
    const double clamped = std::clamp(value, 0.0, 1.0);
    return static_cast<std::uint8_t>(std::floor(clamped * 255.0 + 0.5));
  };
  expect(rec2020DirectOutput == std::array<std::uint8_t, 4>{
    encodeLinearU8(transformed.r),
    encodeLinearU8(transformed.g),
    encodeLinearU8(transformed.b),
    13
  }, "ColorAgent C ABI direct RGBA output should encode the destination profile samples and preserve alpha");

  ocl_coloragent_transform* srgbTransform = nullptr;
  const std::string srgbTarget(ocl::coloragent::kSrgbProfile);
  expect(
    ocl_coloragent_transform_compile_with_options(
      agent,
      &format,
      profile,
      ocl_coloragent_transform_compile_options{
        OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
        0,
        srgbTarget.c_str(),
        OCL_COLORAGENT_TRANSFER_ENCODING_PROFILE_ENCODED,
        OCL_COLORAGENT_CHANNEL_LAYOUT_RGBA,
        OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_U8
      },
      &srgbTransform
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should compile an sRGB-linear direct output transform"
  );
  std::array<std::uint8_t, 8> srgbDirectOutput{};
  expect(
    ocl_coloragent_transform_rgb_u8_to_rgba_u8_buffer(
      srgbTransform,
      { rgbSamples.data(), 6, 3, 2 },
      { srgbDirectOutput.data(), srgbDirectOutput.size(), 4, 2 }
    ) == OCL_COLORAGENT_ICC_PROFILE_WRITER_FAILURE,
    "ColorAgent C ABI should reject RGB u8 buffers to RGBA u8"
  );

  std::array<std::uint8_t, 8> rgbaDirectOutput{};
  expect(
    ocl_coloragent_transform_rgba_u8_to_rgba_u8_buffer(
      srgbTransform,
      { rgbaSamples.data(), rgbaSamples.size(), 4, 2 },
      { rgbaDirectOutput.data(), rgbaDirectOutput.size(), 4, 2 }
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should transform RGBA u8 buffers to RGBA u8"
  );
  expect(rgbaDirectOutput == std::array<std::uint8_t, 8>{ 255, 0, 0, 13, 0, 255, 0, 29 },
    "ColorAgent C ABI RGBA to RGBA direct output should carry source alpha");

  const std::array<std::uint8_t, 16> paddedRgbImage{
    255, 0, 0, 0, 255, 0, 0xee, 0xee,
    0, 0, 255, 255, 255, 255, 0xee, 0xee
  };
  std::array<double, 16> paddedRgbImageOutput{};
  paddedRgbImageOutput.fill(-1.0);
  expect(
    ocl_coloragent_transform_rgb_u8_image(
      transform,
      { paddedRgbImage.data(), paddedRgbImage.size(), 3, 8, 2, 2 },
      { paddedRgbImageOutput.data(), paddedRgbImageOutput.size(), 3, 8, 2, 2 }
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should transform RGB u8 row-stride images to linear RGB f64"
  );
  expectClose(paddedRgbImageOutput[0], transformed.r, 0.000000000001, "row-stride RGB red r should match scalar");
  expectClose(paddedRgbImageOutput[1], transformed.g, 0.000000000001, "row-stride RGB red g should match scalar");
  expectClose(paddedRgbImageOutput[2], transformed.b, 0.000000000001, "row-stride RGB red b should match scalar");
  expectClose(paddedRgbImageOutput[3], transformedGreen.r, 0.000000000001, "row-stride RGB green r should match scalar");
  expectClose(paddedRgbImageOutput[8], transformedBlue.r, 0.000000000001, "row-stride RGB blue r should match scalar");
  expect(paddedRgbImageOutput[6] == -1.0 && paddedRgbImageOutput[7] == -1.0,
    "ColorAgent C ABI row-stride RGB output should not write first-row padding");
  expect(paddedRgbImageOutput[14] == -1.0 && paddedRgbImageOutput[15] == -1.0,
    "ColorAgent C ABI row-stride RGB output should not write second-row padding");

  std::array<std::uint8_t, 20> paddedRgbDirectOutput{};
  paddedRgbDirectOutput.fill(77);
  expect(
    ocl_coloragent_transform_rgb_u8_to_rgba_u8_image(
      srgbTransform,
      { paddedRgbImage.data(), paddedRgbImage.size(), 3, 8, 2, 2 },
      { paddedRgbDirectOutput.data(), paddedRgbDirectOutput.size(), 4, 10, 2, 2 }
    ) == OCL_COLORAGENT_ICC_PROFILE_WRITER_FAILURE,
    "ColorAgent C ABI should reject RGB u8 row-stride images to RGBA u8"
  );
  expect(paddedRgbDirectOutput == std::array<std::uint8_t, 20>{
    77, 77, 77, 77, 77, 77, 77, 77, 77, 77,
    77, 77, 77, 77, 77, 77, 77, 77, 77, 77
  }, "ColorAgent C ABI rejected row-stride RGB direct output should not write");

  std::array<std::uint8_t, 20> shortImageOutput{};
  shortImageOutput.fill(88);
  expect(
    ocl_coloragent_transform_rgb_u8_to_rgba_u8_image(
      srgbTransform,
      { paddedRgbImage.data(), paddedRgbImage.size(), 3, 8, 2, 2 },
      { shortImageOutput.data(), 17, 4, 10, 2, 2 }
    ) == OCL_COLORAGENT_ICC_PROFILE_OUTPUT_BUFFER_TOO_SMALL,
    "ColorAgent C ABI should reject too-short row-stride output before writing"
  );
  std::array<std::uint8_t, 20> unchangedShortImageOutput{};
  unchangedShortImageOutput.fill(88);
  expect(shortImageOutput == unchangedShortImageOutput,
    "ColorAgent C ABI rejected row-stride image output should not partially write");

  const ocl_coloragent_color_frame_format format16{
    1,
    1,
    16,
    OCL_COLORAGENT_SAMPLE_STORAGE_U16LE,
    bands,
    3
  };
  ocl_coloragent_transform* srgb16Transform = nullptr;
  expect(
    ocl_coloragent_transform_compile_with_options(
      agent,
      &format16,
      linearProfile,
      ocl_coloragent_transform_compile_options{
        OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
        0,
        srgbTarget.c_str(),
        OCL_COLORAGENT_TRANSFER_ENCODING_LINEAR,
        OCL_COLORAGENT_CHANNEL_LAYOUT_RGB,
        OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_F64
      },
      &srgb16Transform
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should compile an sRGB-linear u16le transform"
  );
  const std::array<std::uint8_t, 12> rgb16Samples{
    0x00, 0x00, 0x00, 0x80, 0xff, 0xff,
    0xff, 0xff, 0x00, 0x00, 0x00, 0x00
  };
  std::array<double, 6> rgb16Output{};
  expect(
    ocl_coloragent_transform_rgb_u16le_buffer(
      srgb16Transform,
      { rgb16Samples.data(), rgb16Samples.size(), 6, 2 },
      { rgb16Output.data(), rgb16Output.size(), 3, 2 }
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should transform RGB u16le buffers to linear RGB f64"
  );
  expectClose(rgb16Output[0], 0.0, 0.000000000001, "u16le RGB black channel should be zero");
  expectClose(rgb16Output[1], 32768.0 / 65535.0, 0.000000000001, "u16le RGB mid channel should normalize");
  expectClose(rgb16Output[2], 1.0, 0.000000000001, "u16le RGB white channel should normalize");
  expectClose(rgb16Output[3], 1.0, 0.000000000001, "u16le RGB second red channel should normalize");

  const std::array<std::uint8_t, 16> rgba16Samples{
    0x00, 0x00, 0x00, 0x80, 0xff, 0xff, 0x00, 0x80,
    0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff
  };
  std::array<double, 6> rgba16Output{};
  expect(
    ocl_coloragent_transform_rgba_u16le_buffer(
      srgb16Transform,
      { rgba16Samples.data(), rgba16Samples.size(), 8, 2 },
      { rgba16Output.data(), rgba16Output.size(), 3, 2 }
    ) == OCL_COLORAGENT_ICC_PROFILE_WRITER_FAILURE,
    "ColorAgent C ABI should reject RGBA u16le buffers to linear RGB f64"
  );

  ocl_coloragent_transform* srgb16DirectTransform = nullptr;
  expect(
    ocl_coloragent_transform_compile_with_options(
      agent,
      &format16,
      linearProfile,
      ocl_coloragent_transform_compile_options{
        OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
        0,
        srgbTarget.c_str(),
        OCL_COLORAGENT_TRANSFER_ENCODING_PROFILE_ENCODED,
        OCL_COLORAGENT_CHANNEL_LAYOUT_RGBA,
        OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_U8
      },
      &srgb16DirectTransform
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should compile an sRGB-linear u16le direct output transform"
  );
  std::array<std::uint8_t, 8> rgba16DirectOutput{};
  expect(
    ocl_coloragent_transform_rgba_u16le_to_rgba_u8_buffer(
      srgb16DirectTransform,
      { rgba16Samples.data(), rgba16Samples.size(), 8, 2 },
      { rgba16DirectOutput.data(), rgba16DirectOutput.size(), 4, 2 }
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should transform RGBA u16le buffers to RGBA u8"
  );
  expect(rgba16DirectOutput == std::array<std::uint8_t, 8>{ 0, 188, 255, 128, 255, 0, 0, 255 },
    "ColorAgent C ABI RGBA u16le direct output should encode colour and linearly quantize alpha");

  std::array<std::uint8_t, 20> paddedRgba16Image{};
  std::copy(rgba16Samples.begin(), rgba16Samples.begin() + 8, paddedRgba16Image.begin());
  std::copy(rgba16Samples.begin() + 8, rgba16Samples.end(), paddedRgba16Image.begin() + 10);
  paddedRgba16Image[8] = 0xee;
  paddedRgba16Image[9] = 0xee;
  paddedRgba16Image[18] = 0xee;
  paddedRgba16Image[19] = 0xee;
  std::array<std::uint8_t, 12> paddedRgba16DirectOutput{};
  paddedRgba16DirectOutput.fill(77);
  expect(
    ocl_coloragent_transform_rgba_u16le_to_rgba_u8_image(
      srgb16DirectTransform,
      { paddedRgba16Image.data(), paddedRgba16Image.size(), 8, 10, 1, 2 },
      { paddedRgba16DirectOutput.data(), paddedRgba16DirectOutput.size(), 4, 6, 1, 2 }
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should transform RGBA u16le row-stride images to RGBA u8"
  );
  expect(paddedRgba16DirectOutput == std::array<std::uint8_t, 12>{
    0, 188, 255, 128, 77, 77,
    255, 0, 0, 255, 77, 77
  }, "ColorAgent C ABI row-stride RGBA u16le direct output should preserve destination padding");

  std::array<std::uint8_t, 4> storageMismatchOutput{ 77, 77, 77, 77 };
  expect(
    ocl_coloragent_transform_rgb_u8_to_rgba_u8_buffer(
      srgb16DirectTransform,
      { rgbSamples.data(), 3, 3, 1 },
      { storageMismatchOutput.data(), storageMismatchOutput.size(), 4, 1 }
    ) == OCL_COLORAGENT_ICC_PROFILE_WRITER_FAILURE,
    "ColorAgent C ABI should reject u8 execution against a u16le transform"
  );
  expect(storageMismatchOutput == std::array<std::uint8_t, 4>{ 77, 77, 77, 77 },
    "ColorAgent C ABI storage mismatch should not partially write");

  const char* grayBands[] = { "L" };
  const ocl_coloragent_color_frame_format grayFormat{
    1,
    1,
    8,
    OCL_COLORAGENT_SAMPLE_STORAGE_U8,
    grayBands,
    1
  };
  ocl_coloragent_transform* grayTransform = nullptr;
  expect(
    ocl_coloragent_transform_compile_with_options(
      agent,
      &grayFormat,
      profile,
      ocl_coloragent_transform_compile_options{
        OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
        0,
        targetProfile.c_str(),
        OCL_COLORAGENT_TRANSFER_ENCODING_LINEAR,
        OCL_COLORAGENT_CHANNEL_LAYOUT_RGB,
        OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_F64
      },
      &grayTransform
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should compile a gray transform handle"
  );
  const std::array<std::uint8_t, 3> graySamples{ 0, 128, 255 };
  std::array<double, 9> grayOutput{};
  expect(
    ocl_coloragent_transform_gray_u8_buffer(
      grayTransform,
      { graySamples.data(), graySamples.size(), 1, 3 },
      { grayOutput.data(), grayOutput.size(), 3, 3 }
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI transform should execute gray u8 buffers"
  );
  expectClose(grayOutput[0], 0.0, 0.000000000001, "gray buffer black r should be zero");
  expectClose(grayOutput[1], 0.0, 0.000000000001, "gray buffer black g should be zero");
  expectClose(grayOutput[2], 0.0, 0.000000000001, "gray buffer black b should be zero");
  expect(grayOutput[3] > 0.0 && grayOutput[3] < 1.0,
    "gray buffer mid sample should decode inside normalized range");
  expectClose(grayOutput[6], 1.0, 0.0005, "gray buffer white r should be one");
  expectClose(grayOutput[7], 1.0, 0.0005, "gray buffer white g should be one");
  expectClose(grayOutput[8], 1.0, 0.0005, "gray buffer white b should be one");

  ocl_coloragent_transform* graySrgbTransform = nullptr;
  expect(
    ocl_coloragent_transform_compile_with_options(
      agent,
      &grayFormat,
      profile,
      ocl_coloragent_transform_compile_options{
        OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
        0,
        srgbTarget.c_str(),
        OCL_COLORAGENT_TRANSFER_ENCODING_PROFILE_ENCODED,
        OCL_COLORAGENT_CHANNEL_LAYOUT_RGBA,
        OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_U8
      },
      &graySrgbTransform
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should compile a gray sRGB-linear direct output transform"
  );
  std::array<std::uint8_t, 12> grayDirectOutput{};
  grayDirectOutput.fill(77);
  expect(
    ocl_coloragent_transform_gray_u8_to_rgba_u8_buffer(
      graySrgbTransform,
      { graySamples.data(), graySamples.size(), 1, 3 },
      { grayDirectOutput.data(), grayDirectOutput.size(), 4, 3 }
    ) == OCL_COLORAGENT_ICC_PROFILE_WRITER_FAILURE,
    "ColorAgent C ABI should reject gray u8 buffers to RGBA u8"
  );
  expect(grayDirectOutput == std::array<std::uint8_t, 12>{ 77, 77, 77, 77, 77, 77, 77, 77, 77, 77, 77, 77 },
    "ColorAgent C ABI rejected gray to RGBA direct output should not write");

  const ocl_coloragent_color_frame_format grayFormat16{
    1,
    1,
    16,
    OCL_COLORAGENT_SAMPLE_STORAGE_U16LE,
    grayBands,
    1
  };
  ocl_coloragent_transform* gray16Transform = nullptr;
  expect(
    ocl_coloragent_transform_compile_with_options(
      agent,
      &grayFormat16,
      linearProfile,
      ocl_coloragent_transform_compile_options{
        OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
        0,
        srgbTarget.c_str(),
        OCL_COLORAGENT_TRANSFER_ENCODING_LINEAR,
        OCL_COLORAGENT_CHANNEL_LAYOUT_RGB,
        OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_F64
      },
      &gray16Transform
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should compile a gray u16le transform handle"
  );
  const std::array<std::uint8_t, 6> gray16Samples{
    0x00, 0x00,
    0x00, 0x80,
    0xff, 0xff
  };
  std::array<double, 9> gray16Output{};
  expect(
    ocl_coloragent_transform_gray_u16le_buffer(
      gray16Transform,
      { gray16Samples.data(), gray16Samples.size(), 2, 3 },
      { gray16Output.data(), gray16Output.size(), 3, 3 }
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should transform gray u16le buffers to linear RGB f64"
  );
  expectClose(gray16Output[0], 0.0, 0.000000000001, "u16le gray black r should be zero");
  expectClose(gray16Output[3], 32768.0 / 65535.0, 0.000000000001, "u16le gray mid r should normalize");
  expectClose(gray16Output[6], 1.0, 0.000000000001, "u16le gray white r should be one");

  ocl_coloragent_transform* gray16SrgbTransform = nullptr;
  expect(
    ocl_coloragent_transform_compile_with_options(
      agent,
      &grayFormat16,
      linearProfile,
      ocl_coloragent_transform_compile_options{
        OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
        0,
        srgbTarget.c_str(),
        OCL_COLORAGENT_TRANSFER_ENCODING_PROFILE_ENCODED,
        OCL_COLORAGENT_CHANNEL_LAYOUT_RGBA,
        OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_U8
      },
      &gray16SrgbTransform
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should compile a gray u16le direct output transform handle"
  );
  std::array<std::uint8_t, 12> gray16DirectOutput{};
  gray16DirectOutput.fill(77);
  expect(
    ocl_coloragent_transform_gray_u16le_to_rgba_u8_buffer(
      gray16SrgbTransform,
      { gray16Samples.data(), gray16Samples.size(), 2, 3 },
      { gray16DirectOutput.data(), gray16DirectOutput.size(), 4, 3 }
    ) == OCL_COLORAGENT_ICC_PROFILE_WRITER_FAILURE,
    "ColorAgent C ABI should reject gray u16le buffers to RGBA u8"
  );
  expect(gray16DirectOutput == std::array<std::uint8_t, 12>{ 77, 77, 77, 77, 77, 77, 77, 77, 77, 77, 77, 77 },
    "ColorAgent C ABI rejected gray u16le direct output should not write");

  const ocl_coloragent_color_frame_format formatF32{
    1,
    1,
    32,
    OCL_COLORAGENT_SAMPLE_STORAGE_F32,
    bands,
    3
  };
  ocl_coloragent_transform* srgbF32Transform = nullptr;
  expect(
    ocl_coloragent_transform_compile_with_options(
      agent,
      &formatF32,
      linearProfile,
      ocl_coloragent_transform_compile_options{
        OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
        0,
        srgbTarget.c_str(),
        OCL_COLORAGENT_TRANSFER_ENCODING_LINEAR,
        OCL_COLORAGENT_CHANNEL_LAYOUT_RGB,
        OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_F64
      },
      &srgbF32Transform
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should compile an sRGB-linear f32 transform"
  );
  const std::array<float, 6> rgbF32Samples{
    0.0f, 0.5f, 1.0f,
    1.0f, 0.0f, 0.0f
  };
  std::array<double, 6> rgbF32Output{};
  expect(
    ocl_coloragent_transform_rgb_f32_buffer(
      srgbF32Transform,
      { rgbF32Samples.data(), rgbF32Samples.size(), 3, 2 },
      { rgbF32Output.data(), rgbF32Output.size(), 3, 2 }
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should transform RGB f32 buffers to linear RGB f64"
  );
  expectClose(rgbF32Output[0], 0.0, 0.000000000001, "f32 RGB black channel should pass through");
  expectClose(rgbF32Output[1], 0.5, 0.000000000001, "f32 RGB mid channel should pass through");
  expectClose(rgbF32Output[2], 1.0, 0.000000000001, "f32 RGB white channel should pass through");

  const std::array<float, 8> rgbaF32Samples{
    0.0f, 0.5f, 1.0f, 0.5f,
    1.0f, 0.0f, 0.0f, 1.0f
  };
  ocl_coloragent_transform* srgbF32DirectTransform = nullptr;
  expect(
    ocl_coloragent_transform_compile_with_options(
      agent,
      &formatF32,
      linearProfile,
      ocl_coloragent_transform_compile_options{
        OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
        0,
        srgbTarget.c_str(),
        OCL_COLORAGENT_TRANSFER_ENCODING_PROFILE_ENCODED,
        OCL_COLORAGENT_CHANNEL_LAYOUT_RGBA,
        OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_U8
      },
      &srgbF32DirectTransform
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should compile an sRGB-linear f32 direct output transform"
  );
  std::array<std::uint8_t, 8> rgbaF32DirectOutput{};
  expect(
    ocl_coloragent_transform_rgba_f32_to_rgba_u8_buffer(
      srgbF32DirectTransform,
      { rgbaF32Samples.data(), rgbaF32Samples.size(), 4, 2 },
      { rgbaF32DirectOutput.data(), rgbaF32DirectOutput.size(), 4, 2 }
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should transform RGBA f32 buffers to RGBA u8"
  );
  expect(rgbaF32DirectOutput == std::array<std::uint8_t, 8>{ 0, 188, 255, 128, 255, 0, 0, 255 },
    "ColorAgent C ABI RGBA f32 direct output should encode color and quantize alpha");

  std::array<float, 6> invalidF32Samples{
    0.0f, 0.5f, std::numeric_limits<float>::quiet_NaN(),
    1.0f, 0.0f, 0.0f
  };
  std::array<std::uint8_t, 8> invalidF32Output{};
  invalidF32Output.fill(77);
  expect(
    ocl_coloragent_transform_rgb_f32_to_rgba_u8_buffer(
      srgbF32DirectTransform,
      { invalidF32Samples.data(), invalidF32Samples.size(), 3, 2 },
      { invalidF32Output.data(), invalidF32Output.size(), 4, 2 }
    ) == OCL_COLORAGENT_ICC_PROFILE_INVALID_SAMPLE,
    "ColorAgent C ABI should reject non-finite f32 source samples"
  );
  expect(invalidF32Output == std::array<std::uint8_t, 8>{ 77, 77, 77, 77, 77, 77, 77, 77 },
    "ColorAgent C ABI invalid f32 source should not partially write");

  const ocl_coloragent_color_frame_format formatF64{
    1,
    1,
    64,
    OCL_COLORAGENT_SAMPLE_STORAGE_F64,
    bands,
    3
  };
  ocl_coloragent_transform* srgbF64Transform = nullptr;
  expect(
    ocl_coloragent_transform_compile_with_options(
      agent,
      &formatF64,
      linearProfile,
      ocl_coloragent_transform_compile_options{
        OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
        0,
        srgbTarget.c_str(),
        OCL_COLORAGENT_TRANSFER_ENCODING_PROFILE_ENCODED,
        OCL_COLORAGENT_CHANNEL_LAYOUT_RGBA,
        OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_U8
      },
      &srgbF64Transform
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should compile an sRGB-linear f64 transform"
  );
  const std::array<double, 16> paddedRgbF64Image{
    0.0, 0.5, 1.0, 1.0, 0.0, 0.0, -1.0, -1.0,
    0.0, 1.0, 0.0, 1.0, 1.0, 1.0, -1.0, -1.0
  };
  std::array<std::uint8_t, 20> paddedRgbF64DirectOutput{};
  paddedRgbF64DirectOutput.fill(77);
  expect(
    ocl_coloragent_transform_rgb_f64_to_rgba_u8_image(
      srgbF64Transform,
      { paddedRgbF64Image.data(), paddedRgbF64Image.size(), 3, 8, 2, 2 },
      { paddedRgbF64DirectOutput.data(), paddedRgbF64DirectOutput.size(), 4, 10, 2, 2 }
    ) == OCL_COLORAGENT_ICC_PROFILE_WRITER_FAILURE,
    "ColorAgent C ABI should reject RGB f64 row-stride images to RGBA u8"
  );
  expect(paddedRgbF64DirectOutput == std::array<std::uint8_t, 20>{
    77, 77, 77, 77, 77, 77, 77, 77, 77, 77,
    77, 77, 77, 77, 77, 77, 77, 77, 77, 77
  }, "ColorAgent C ABI rejected row-stride RGB f64 direct output should not write");

  const std::array<double, 6> linearRgbSamples{
    0.0, 0.5, 1.0,
    0.5, 0.5, 0.5
  };
  const std::string srgbLinearDisplayTarget(ocl::coloragent::kSrgbLinearProfile);
  const std::array<std::uint8_t, 2> linearAlpha{ 7, 9 };
  std::array<std::uint8_t, 8> linearSrgbOutput{};
  expect(
    ocl_coloragent_linear_rgb_f64_to_display_srgb_rgba_u8_buffer(
      srgbLinearDisplayTarget.c_str(),
      { linearRgbSamples.data(), linearRgbSamples.size(), 3, 2 },
      { linearAlpha.data(), linearAlpha.size(), 1, 2 },
      { linearSrgbOutput.data(), linearSrgbOutput.size(), 4, 2 }
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should encode linear sRGB RGB f64 samples to Display sRGB RGBA u8"
  );
  expect(linearSrgbOutput == std::array<std::uint8_t, 8>{ 0, 188, 255, 7, 188, 188, 188, 9 },
    "ColorAgent C ABI linear sRGB output should encode channels and carry alpha");

  const std::array<double, 16> paddedLinearRgbSamples{
    0.0, 0.5, 1.0, 0.5, 0.5, 0.5, -1.0, -1.0,
    1.0, 0.0, 0.0, 0.0, 1.0, 0.0, -1.0, -1.0
  };
  const std::array<std::uint8_t, 6> paddedLinearAlpha{ 7, 9, 0xee, 11, 13, 0xee };
  std::array<std::uint8_t, 20> paddedLinearSrgbOutput{};
  paddedLinearSrgbOutput.fill(77);
  expect(
    ocl_coloragent_linear_rgb_f64_to_display_srgb_rgba_u8_image(
      srgbLinearDisplayTarget.c_str(),
      { paddedLinearRgbSamples.data(), paddedLinearRgbSamples.size(), 3, 8, 2, 2 },
      { paddedLinearAlpha.data(), paddedLinearAlpha.size(), 1, 3, 2, 2 },
      { paddedLinearSrgbOutput.data(), paddedLinearSrgbOutput.size(), 4, 10, 2, 2 }
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should encode linear RGB f64 row-stride images to Display sRGB RGBA u8"
  );
  expect(paddedLinearSrgbOutput == std::array<std::uint8_t, 20>{
    0, 188, 255, 7, 188, 188, 188, 9, 77, 77,
    255, 0, 0, 11, 0, 255, 0, 13, 77, 77
  }, "ColorAgent C ABI linear RGB f64 row-stride output should encode pixels and preserve padding");

  const std::string rec2020Target(ocl::coloragent::kRec2020LinearProfile);
  const std::array<double, 3> linearRec2020Neutral{ 0.5, 0.5, 0.5 };
  std::array<std::uint8_t, 4> linearRec2020Output{};
  expect(
    ocl_coloragent_linear_rgb_f64_to_display_srgb_rgba_u8_buffer(
      rec2020Target.c_str(),
      { linearRec2020Neutral.data(), linearRec2020Neutral.size(), 3, 1 },
      { nullptr, 0, 0, 0 },
      { linearRec2020Output.data(), linearRec2020Output.size(), 4, 1 }
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should encode linear Rec.2020 neutral RGB f64 samples to Display sRGB RGBA u8"
  );
  expect(linearRec2020Output == std::array<std::uint8_t, 4>{ 188, 188, 188, 255 },
    "ColorAgent C ABI Rec.2020 neutral display output should remain neutral and opaque");

  const std::array<double, 3> linearGraySamples{ 0.0, 0.5, 1.0 };
  std::array<std::uint8_t, 12> linearGrayOutput{};
  expect(
    ocl_coloragent_linear_gray_f64_to_display_srgb_rgba_u8_buffer(
      srgbLinearDisplayTarget.c_str(),
      { linearGraySamples.data(), linearGraySamples.size(), 1, 3 },
      { nullptr, 0, 0, 0 },
      { linearGrayOutput.data(), linearGrayOutput.size(), 4, 3 }
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "ColorAgent C ABI should encode linear gray f64 samples to Display sRGB RGBA u8"
  );
  expect(linearGrayOutput == std::array<std::uint8_t, 12>{ 0, 0, 0, 255, 188, 188, 188, 255, 255, 255, 255, 255 },
    "ColorAgent C ABI linear gray output should encode luminance and write opaque alpha");

  std::array<std::uint8_t, 4> unsupportedLinearOutput{ 77, 77, 77, 77 };
  expect(
    ocl_coloragent_linear_rgb_f64_to_display_srgb_rgba_u8_buffer(
      "display-p3",
      { linearRec2020Neutral.data(), linearRec2020Neutral.size(), 3, 1 },
      { nullptr, 0, 0, 0 },
      { unsupportedLinearOutput.data(), unsupportedLinearOutput.size(), 4, 1 }
    ) == OCL_COLORAGENT_ICC_PROFILE_WRITER_FAILURE,
    "ColorAgent C ABI should reject unsupported linear RGB display source profiles"
  );
  expect(unsupportedLinearOutput == std::array<std::uint8_t, 4>{ 77, 77, 77, 77 },
    "ColorAgent C ABI rejected linear RGB display output should not partially write");

  ocl_coloragent_transform_free(srgbF64Transform);
  ocl_coloragent_transform_free(srgbF32DirectTransform);
  ocl_coloragent_transform_free(srgbF32Transform);
  ocl_coloragent_transform_free(gray16SrgbTransform);
  ocl_coloragent_transform_free(gray16Transform);
  ocl_coloragent_transform_free(graySrgbTransform);
  ocl_coloragent_transform_free(grayTransform);
  ocl_coloragent_transform_free(srgb16DirectTransform);
  ocl_coloragent_transform_free(srgb16Transform);
  ocl_coloragent_transform_free(srgbTransform);
  ocl_coloragent_transform_free(transform);
  ocl_coloragent_profile_free(linearProfile);
  ocl_coloragent_profile_free(profile);
  ocl_coloragent_free(agent);
}

void rejectsUnsupportedTransformContracts() {
  ocl::coloragent::TransformOptions badTarget;
  badTarget.destination.profile = "unknown-output-profile";
  expectThrows(
    [&] { (void)ocl::coloragent::compileColorTransform(rgbU8Format(), srgbSourceProfile(), badTarget); },
    "unsupported target profiles should reject at ColorAgent"
  );

  const std::vector<std::uint8_t> malformed = { 1, 2, 3, 4 };
  ocl::coloragent::SourceProfile sourceProfile;
  sourceProfile.iccProfile = malformed;
  const ocl::coloragent::ColorTransformPlan plan =
    ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile);
  expect(plan.transformRequired, "malformed source ICC should require an unavailable transform");
  expect(!plan.transformAvailable, "malformed source ICC should not compile a transform");
  expectThrows(
    [&] { (void)ocl::coloragent::transformDecodedRgb(plan, rgbU8Format(), 255, 0, 0); },
    "unavailable required transform should reject sample conversion"
  );
}

void executesGenericColorProgramPrimitives() {
  ocl::coloragent::ColorProgram program;
  program.label = "color-program-generic-math-proof";
  program.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  program.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;

  const auto affineScale = appendTestTripletParameters(program, "affine.scale", { 2.0f, 3.0f, 4.0f });
  const auto affineOffset = appendTestTripletParameters(program, "affine.offset", { 0.1f, 0.2f, 0.3f });
  const auto clampMin = appendTestTripletParameters(program, "clamp.min", { 0.25f, 0.75f, 1.25f });
  const auto clampMax = appendTestTripletParameters(program, "clamp.max", { 0.35f, 1.00f, 2.00f });
  const auto powerExponent = appendTestTripletParameters(program, "power.exponent", { 2.0f, 1.0f, 0.5f });

  ocl::coloragent::ColorProgramOperation affine;
  affine.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  affine.label = "generic-affine";
  affine.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  affine.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  affine.componentAffine.scale = affineScale;
  affine.componentAffine.offset = affineOffset;
  program.operations.push_back(affine);

  ocl::coloragent::ColorProgramOperation clamp;
  clamp.kind = ocl::coloragent::ColorProgramOperationKind::componentClampTriplet;
  clamp.label = "generic-clamp";
  clamp.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  clamp.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  clamp.componentClamp.minimum = clampMin;
  clamp.componentClamp.maximum = clampMax;
  program.operations.push_back(clamp);

  ocl::coloragent::ColorProgramOperation power;
  power.kind = ocl::coloragent::ColorProgramOperationKind::componentPowerTriplet;
  power.label = "generic-power";
  power.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  power.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  power.componentPower.exponent = powerExponent;
  program.operations.push_back(power);

  expect(ocl::coloragent::finalizeColorProgram(program).ok(),
    "generic ColorProgram primitives should finalize");
  expect(program.identityInput.find("componentAffine") == std::string::npos,
    "ColorProgram identity input should use stable opcode values, not C++ enum spellings");
  const auto snapshot =
    ocl::coloragent::captureParameterSnapshot(program, ocl::coloragent::defaultParameterBlock(program));
  const auto result = ocl::coloragent::executeColorProgramD50LinearXyz(
    program,
    snapshot,
    { 0.1, 0.2, 0.3 }
  );
  expect(result.ok(), "generic ColorProgram primitives should execute");
  expectClose(result.value.x, 0.09, 0.000001,
    "generic affine/clamp/power X should match scalar math");
  expectClose(result.value.y, 0.8, 0.000001,
    "generic affine/clamp/power Y should match scalar math");
  expectClose(result.value.z, std::sqrt(1.5), 0.000001,
    "generic affine/clamp/power Z should match scalar math");

  ocl::coloragent::ColorProcessor processor;
  expect(ocl::coloragent::compileScalarColorProcessor(program, processor).ok(),
    "generic ColorProgram primitives should compile to the scalar reference processor");
  ocl::coloragent::ColorProcessorResourcePlan resources;
  expect(ocl::coloragent::describeColorProcessorResources(processor, resources).ok(),
    "generic ColorProgram primitives should describe processor resources");
  expect(resources.descriptors[0].elementCount == 3,
    "generic ColorProgram operation constants should expose one record per operation");
  ocl::coloragent::ColorProcessorResourcePayloadSet payloads;
  expect(ocl::coloragent::materializeColorProcessorResources(processor, snapshot, payloads).ok(),
    "generic ColorProgram primitives should materialize processor resources");
  expect(payloads.payloads[0].bytes.size() == resources.descriptors[0].byteLength,
    "generic ColorProgram operation constants should match the descriptor length");

  ocl::coloragent::ParameterBlock invalidClampBlock =
    ocl::coloragent::defaultParameterBlock(program);
  expect(ocl::coloragent::setParameterValue(invalidClampBlock, program, clampMax.values[0].index, 0.1f).ok(),
    "generic ColorProgram proof should allow parameter mutation before execution");
  const auto invalidClampSnapshot =
    ocl::coloragent::captureParameterSnapshot(program, invalidClampBlock);
  expect(
    ocl::coloragent::executeColorProgramD50LinearXyz(
      program,
      invalidClampSnapshot,
      { 0.1, 0.2, 0.3 }
    ).status == ocl::coloragent::ExecutionStatus::invalidPolicy,
    "generic clamp should reject dynamic minimum/maximum inversions"
  );

  ocl::coloragent::ColorProgram invalidRefProgram = program;
  invalidRefProgram.identity.clear();
  invalidRefProgram.identityInput.clear();
  invalidRefProgram.operations[0].componentAffine.scale.values[1].index = 100000;
  expect(!ocl::coloragent::finalizeColorProgram(invalidRefProgram).ok(),
    "generic ColorProgram primitives should reject invalid parameter refs");

  ocl::coloragent::ColorProgram offsetDivideProgram;
  offsetDivideProgram.label = "color-program-generic-offset-divide-proof";
  offsetDivideProgram.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  offsetDivideProgram.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  const auto offsetDivideDivisor =
    appendTestTripletParameters(offsetDivideProgram, "offset-divide.divisor", { 2.0f, 4.0f, 8.0f });
  const auto offsetDivideOffset =
    appendTestTripletParameters(offsetDivideProgram, "offset-divide.offset", { -1.0f, -2.0f, -4.0f });
  ocl::coloragent::ColorProgramOperation offsetDivide;
  offsetDivide.kind = ocl::coloragent::ColorProgramOperationKind::componentOffsetDivideTriplet;
  offsetDivide.label = "generic-offset-divide";
  offsetDivide.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  offsetDivide.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  offsetDivide.componentAffine.scale = offsetDivideDivisor;
  offsetDivide.componentAffine.offset = offsetDivideOffset;
  offsetDivideProgram.operations.push_back(offsetDivide);
  expect(ocl::coloragent::finalizeColorProgram(offsetDivideProgram).ok(),
    "generic offset/divide ColorProgram primitive should finalize");
  const auto offsetDivideSnapshot = ocl::coloragent::captureParameterSnapshot(
    offsetDivideProgram,
    ocl::coloragent::defaultParameterBlock(offsetDivideProgram)
  );
  const auto offsetDivideResult = ocl::coloragent::executeColorProgramD50LinearXyz(
    offsetDivideProgram,
    offsetDivideSnapshot,
    { 5.0, 10.0, 20.0 }
  );
  expect(offsetDivideResult.ok(), "generic offset/divide ColorProgram primitive should execute");
  expectClose(offsetDivideResult.value.x, 2.0, 0.0,
    "generic offset/divide X should match scalar math");
  expectClose(offsetDivideResult.value.y, 2.0, 0.0,
    "generic offset/divide Y should match scalar math");
  expectClose(offsetDivideResult.value.z, 2.0, 0.0,
    "generic offset/divide Z should match scalar math");

  ocl::coloragent::ColorProgram scratchProgram;
  scratchProgram.label = "color-program-scratch-triplet-proof";
  scratchProgram.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  scratchProgram.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  scratchProgram.scratchTripletCount = 1;
  const auto scratchScale =
    appendTestTripletParameters(scratchProgram, "scratch-save.scale", { 2.0f, 3.0f, 4.0f });
  const auto scratchOffset =
    appendTestTripletParameters(scratchProgram, "scratch-save.offset", { 0.0f, 0.0f, 0.0f });
  const auto currentScale =
    appendTestTripletParameters(scratchProgram, "current-overwrite.scale", { 10.0f, 10.0f, 10.0f });
  const auto currentOffset =
    appendTestTripletParameters(scratchProgram, "current-overwrite.offset", { 0.0f, 0.0f, 0.0f });
  const auto restoreScale =
    appendTestTripletParameters(scratchProgram, "scratch-restore.scale", { 1.0f, 1.0f, 1.0f });
  const auto restoreOffset =
    appendTestTripletParameters(scratchProgram, "scratch-restore.offset", { 0.5f, 0.5f, 0.5f });

  ocl::coloragent::ColorProgramOperation saveScratch;
  saveScratch.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  saveScratch.label = "generic-save-scratch";
  saveScratch.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  saveScratch.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  saveScratch.destination = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    0
  };
  saveScratch.componentAffine.scale = scratchScale;
  saveScratch.componentAffine.offset = scratchOffset;
  scratchProgram.operations.push_back(saveScratch);

  ocl::coloragent::ColorProgramOperation overwriteCurrent;
  overwriteCurrent.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  overwriteCurrent.label = "generic-overwrite-current";
  overwriteCurrent.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  overwriteCurrent.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  overwriteCurrent.componentAffine.scale = currentScale;
  overwriteCurrent.componentAffine.offset = currentOffset;
  scratchProgram.operations.push_back(overwriteCurrent);

  ocl::coloragent::ColorProgramOperation restoreScratch;
  restoreScratch.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  restoreScratch.label = "generic-restore-scratch";
  restoreScratch.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  restoreScratch.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  restoreScratch.source = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    0
  };
  restoreScratch.componentAffine.scale = restoreScale;
  restoreScratch.componentAffine.offset = restoreOffset;
  scratchProgram.operations.push_back(restoreScratch);

  expect(ocl::coloragent::finalizeColorProgram(scratchProgram).ok(),
    "scratch-triplet ColorProgram should finalize");
  expect(scratchProgram.identityInput.find("scratch_triplets=1") != std::string::npos,
    "scratch-triplet count should be part of ColorProgram identity input");
  expect(scratchProgram.identityInput.find(":source=1:0:destination=0:0") != std::string::npos,
    "scratch-triplet source ref should be part of ColorProgram identity input");
  const auto scratchSnapshot =
    ocl::coloragent::captureParameterSnapshot(scratchProgram, ocl::coloragent::defaultParameterBlock(scratchProgram));
  const auto scratchResult = ocl::coloragent::executeColorProgramD50LinearXyz(
    scratchProgram,
    scratchSnapshot,
    { 1.0, 2.0, 3.0 }
  );
  expect(scratchResult.ok(), "scratch-triplet ColorProgram should execute");
  expectClose(scratchResult.value.x, 2.5, 0.0,
    "scratch-triplet X should restore saved intermediate");
  expectClose(scratchResult.value.y, 6.5, 0.0,
    "scratch-triplet Y should restore saved intermediate");
  expectClose(scratchResult.value.z, 12.5, 0.0,
    "scratch-triplet Z should restore saved intermediate");
  ocl::coloragent::ColorProcessor scratchProcessor;
  expect(ocl::coloragent::compileScalarColorProcessor(scratchProgram, scratchProcessor).ok(),
    "scratch-triplet ColorProgram should compile");
  ocl::coloragent::ColorProcessorResourcePayloadSet scratchPayloads;
  expect(ocl::coloragent::materializeColorProcessorResources(
    scratchProcessor,
    scratchSnapshot,
    scratchPayloads
  ).ok(), "scratch-triplet ColorProgram resources should materialize");
  expect(scratchPayloads.payloads[0].bytes.size() >= 64 * scratchProgram.operations.size(),
    "scratch-triplet operation constants should include source/destination references");

  ocl::coloragent::ColorProgram invalidScratchRead = scratchProgram;
  invalidScratchRead.identity.clear();
  invalidScratchRead.identityInput.clear();
  invalidScratchRead.operations[0].source = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    0
  };
  expect(!ocl::coloragent::finalizeColorProgram(invalidScratchRead).ok(),
    "scratch-triplet ColorProgram should reject reading scratch before write");

  ocl::coloragent::ColorProgram unaryProgram;
  unaryProgram.label = "color-program-generic-unary-proof";
  unaryProgram.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  unaryProgram.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  ocl::coloragent::ColorProgramOperation absOp;
  absOp.kind = ocl::coloragent::ColorProgramOperationKind::componentAbsTriplet;
  absOp.label = "generic-abs";
  absOp.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  absOp.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  unaryProgram.operations.push_back(absOp);
  ocl::coloragent::ColorProgramOperation sqrtOp;
  sqrtOp.kind = ocl::coloragent::ColorProgramOperationKind::componentSqrtTriplet;
  sqrtOp.label = "generic-sqrt";
  sqrtOp.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  sqrtOp.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  unaryProgram.operations.push_back(sqrtOp);
  ocl::coloragent::ColorProgramOperation expOp;
  expOp.kind = ocl::coloragent::ColorProgramOperationKind::componentExpTriplet;
  expOp.label = "generic-exp";
  expOp.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  expOp.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  unaryProgram.operations.push_back(expOp);
  expect(ocl::coloragent::finalizeColorProgram(unaryProgram).ok(),
    "generic unary ColorProgram primitives should finalize");
  const auto unarySnapshot =
    ocl::coloragent::captureParameterSnapshot(unaryProgram, ocl::coloragent::defaultParameterBlock(unaryProgram));
  const auto unaryResult = ocl::coloragent::executeColorProgramD50LinearXyz(
    unaryProgram,
    unarySnapshot,
    { -4.0, 9.0, 16.0 }
  );
  expect(unaryResult.ok(), "generic unary ColorProgram primitives should execute");
  expectClose(unaryResult.value.x, std::exp(2.0), 0.0,
    "generic abs/sqrt/exp X should match scalar math");
  expectClose(unaryResult.value.y, std::exp(3.0), 0.0,
    "generic abs/sqrt/exp Y should match scalar math");
  expectClose(unaryResult.value.z, std::exp(4.0), 0.0,
    "generic abs/sqrt/exp Z should match scalar math");

  ocl::coloragent::ColorProgram sqrtRejectProgram;
  sqrtRejectProgram.label = "color-program-generic-sqrt-reject-proof";
  sqrtRejectProgram.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  sqrtRejectProgram.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  sqrtRejectProgram.operations.push_back(sqrtOp);
  expect(ocl::coloragent::finalizeColorProgram(sqrtRejectProgram).ok(),
    "generic sqrt rejection proof should finalize");
  const auto sqrtRejectSnapshot = ocl::coloragent::captureParameterSnapshot(
    sqrtRejectProgram,
    ocl::coloragent::defaultParameterBlock(sqrtRejectProgram)
  );
  expect(
    ocl::coloragent::executeColorProgramD50LinearXyz(
      sqrtRejectProgram,
      sqrtRejectSnapshot,
      { -1.0, 0.0, 1.0 }
    ).status == ocl::coloragent::ExecutionStatus::invalidBuffer,
    "generic sqrt should reject negative input"
  );

  ocl::coloragent::ColorProgram horizontalProgram;
  horizontalProgram.label = "color-program-generic-horizontal-proof";
  horizontalProgram.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  horizontalProgram.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  horizontalProgram.scratchTripletCount = 2;
  ocl::coloragent::ColorProgramOperation saveVector;
  saveVector.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  saveVector.label = "save-vector";
  saveVector.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  saveVector.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  saveVector.destination = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    0
  };
  saveVector.componentAffine.scale =
    appendTestTripletParameters(horizontalProgram, "save-vector.scale", { 1.0f, 1.0f, 1.0f });
  saveVector.componentAffine.offset =
    appendTestTripletParameters(horizontalProgram, "save-vector.offset", { 0.0f, 0.0f, 0.0f });
  horizontalProgram.operations.push_back(saveVector);
  ocl::coloragent::ColorProgramOperation horizontalMin;
  horizontalMin.kind = ocl::coloragent::ColorProgramOperationKind::horizontalMinTriplet;
  horizontalMin.label = "generic-horizontal-min";
  horizontalMin.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  horizontalMin.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  horizontalMin.inputValueKind = kTestColorTriplet;
  horizontalMin.outputValueKind = kTestNumericTriplet;
  horizontalMin.source = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    0
  };
  horizontalMin.destination = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    1
  };
  horizontalProgram.operations.push_back(horizontalMin);
  ocl::coloragent::ColorProgramOperation horizontalMax;
  horizontalMax.kind = ocl::coloragent::ColorProgramOperationKind::horizontalMaxTriplet;
  horizontalMax.label = "generic-horizontal-max";
  horizontalMax.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  horizontalMax.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  horizontalMax.inputValueKind = kTestNumericTriplet;
  horizontalMax.outputValueKind = kTestNumericTriplet;
  horizontalMax.source = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    1
  };
  horizontalProgram.operations.push_back(horizontalMax);
  ocl::coloragent::ColorProgramOperation length;
  length.kind = ocl::coloragent::ColorProgramOperationKind::vectorLengthTriplet;
  length.label = "generic-vector-length";
  length.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  length.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  length.inputValueKind = kTestColorTriplet;
  length.outputValueKind = kTestNumericTriplet;
  length.source = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    0
  };
  horizontalProgram.operations.push_back(length);
  ocl::coloragent::ColorProgramOperation sum;
  sum.kind = ocl::coloragent::ColorProgramOperationKind::horizontalSumTriplet;
  sum.label = "generic-horizontal-sum";
  sum.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  sum.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  sum.inputValueKind = kTestColorTriplet;
  sum.outputValueKind = kTestNumericTriplet;
  sum.source = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    0
  };
  horizontalProgram.operations.push_back(sum);
  ocl::coloragent::ColorProgramOperation horizontalOutput;
  horizontalOutput.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  horizontalOutput.label = "generic-horizontal-output";
  horizontalOutput.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  horizontalOutput.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  horizontalOutput.inputValueKind = kTestNumericTriplet;
  horizontalOutput.outputValueKind = kTestColorTriplet;
  horizontalOutput.componentAffine.scale =
    appendTestTripletParameters(horizontalProgram, "horizontal-output.scale", { 1.0f, 1.0f, 1.0f });
  horizontalOutput.componentAffine.offset =
    appendTestTripletParameters(horizontalProgram, "horizontal-output.offset", { 0.0f, 0.0f, 0.0f });
  horizontalProgram.operations.push_back(horizontalOutput);
  expect(ocl::coloragent::finalizeColorProgram(horizontalProgram).ok(),
    "generic horizontal ColorProgram primitives should finalize");
  const auto horizontalSnapshot = ocl::coloragent::captureParameterSnapshot(
    horizontalProgram,
    ocl::coloragent::defaultParameterBlock(horizontalProgram)
  );
  const auto horizontalResult = ocl::coloragent::executeColorProgramD50LinearXyz(
    horizontalProgram,
    horizontalSnapshot,
    { 2.0, 3.0, 6.0 }
  );
  expect(horizontalResult.ok(), "generic horizontal ColorProgram primitives should execute");
  expectClose(horizontalResult.value.x, 11.0, 0.0,
    "generic horizontal sum X should splat scalar sum");
  expectClose(horizontalResult.value.y, 11.0, 0.0,
    "generic horizontal sum Y should splat scalar sum");
  expectClose(horizontalResult.value.z, 11.0, 0.0,
    "generic horizontal sum Z should splat scalar sum");
  ocl::coloragent::ColorProcessor horizontalProcessor;
  expect(ocl::coloragent::compileScalarColorProcessor(horizontalProgram, horizontalProcessor).ok(),
    "generic horizontal ColorProgram primitives should compile");
  ocl::coloragent::ColorProcessorResourcePlan horizontalResources;
  expect(ocl::coloragent::describeColorProcessorResources(horizontalProcessor, horizontalResources).ok(),
    "generic horizontal ColorProgram primitives should describe resources");
  expect(horizontalResources.descriptors[0].elementCount == horizontalProgram.operations.size(),
    "generic horizontal operation constants should expose one record per operation");

  ocl::coloragent::ColorProgram binaryProgram;
  binaryProgram.label = "color-program-generic-binary-proof";
  binaryProgram.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  binaryProgram.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  binaryProgram.scratchTripletCount = 2;
  const auto binaryIdentityScale =
    appendTestTripletParameters(binaryProgram, "binary-identity.scale", { 1.0f, 1.0f, 1.0f });
  const auto binaryIdentityOffset =
    appendTestTripletParameters(binaryProgram, "binary-identity.offset", { 0.0f, 0.0f, 0.0f });
  const auto binaryRightScale =
    appendTestTripletParameters(binaryProgram, "binary-right.scale", { 2.0f, 4.0f, 8.0f });
  const auto binaryRightOffset =
    appendTestTripletParameters(binaryProgram, "binary-right.offset", { 0.0f, 0.0f, 0.0f });

  ocl::coloragent::ColorProgramOperation saveLeft;
  saveLeft.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  saveLeft.label = "save-left";
  saveLeft.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  saveLeft.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  saveLeft.destination = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    0
  };
  saveLeft.componentAffine.scale = binaryIdentityScale;
  saveLeft.componentAffine.offset = binaryIdentityOffset;
  binaryProgram.operations.push_back(saveLeft);

  ocl::coloragent::ColorProgramOperation saveRight;
  saveRight.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  saveRight.label = "save-right";
  saveRight.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  saveRight.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  saveRight.destination = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    1
  };
  saveRight.componentAffine.scale = binaryRightScale;
  saveRight.componentAffine.offset = binaryRightOffset;
  binaryProgram.operations.push_back(saveRight);

  ocl::coloragent::ColorProgramOperation add;
  add.kind = ocl::coloragent::ColorProgramOperationKind::componentAddTriplet;
  add.label = "generic-add";
  add.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  add.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  add.source = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    0
  };
  add.componentBinary.right = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    1
  };
  binaryProgram.operations.push_back(add);

  ocl::coloragent::ColorProgramOperation subtract = add;
  subtract.kind = ocl::coloragent::ColorProgramOperationKind::componentSubtractTriplet;
  subtract.label = "generic-subtract";
  subtract.source = {};
  subtract.componentBinary.right = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    0
  };
  binaryProgram.operations.push_back(subtract);

  ocl::coloragent::ColorProgramOperation multiply = add;
  multiply.kind = ocl::coloragent::ColorProgramOperationKind::componentMultiplyTriplet;
  multiply.label = "generic-multiply";
  multiply.source = {};
  multiply.componentBinary.right = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    0
  };
  binaryProgram.operations.push_back(multiply);

  ocl::coloragent::ColorProgramOperation divide = multiply;
  divide.kind = ocl::coloragent::ColorProgramOperationKind::componentDivideTriplet;
  divide.label = "generic-divide";
  divide.componentBinary.right = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    1
  };
  binaryProgram.operations.push_back(divide);

  expect(ocl::coloragent::finalizeColorProgram(binaryProgram).ok(),
    "generic binary ColorProgram primitives should finalize");
  expect(binaryProgram.identityInput.find(":right=1:1") != std::string::npos,
    "generic binary right operand should be part of ColorProgram identity input");
  const auto binarySnapshot =
    ocl::coloragent::captureParameterSnapshot(binaryProgram, ocl::coloragent::defaultParameterBlock(binaryProgram));
  const auto binaryResult = ocl::coloragent::executeColorProgramD50LinearXyz(
    binaryProgram,
    binarySnapshot,
    { 1.0, 2.0, 3.0 }
  );
  expect(binaryResult.ok(), "generic binary ColorProgram primitives should execute");
  expectClose(binaryResult.value.x, 1.0, 0.0,
    "generic binary X should match scalar math");
  expectClose(binaryResult.value.y, 2.0, 0.0,
    "generic binary Y should match scalar math");
  expectClose(binaryResult.value.z, 3.0, 0.0,
    "generic binary Z should match scalar math");

  ocl::coloragent::ColorProgram divideByZeroProgram = binaryProgram;
  divideByZeroProgram.identity.clear();
  divideByZeroProgram.identityInput.clear();
  divideByZeroProgram.parameters[binaryRightScale.values[0].index].defaultValue = 0.0;
  expect(ocl::coloragent::finalizeColorProgram(divideByZeroProgram).ok(),
    "generic divide-by-zero proof should finalize");
  const auto divideByZeroSnapshot = ocl::coloragent::captureParameterSnapshot(
    divideByZeroProgram,
    ocl::coloragent::defaultParameterBlock(divideByZeroProgram)
  );
  expect(
    ocl::coloragent::executeColorProgramD50LinearXyz(
      divideByZeroProgram,
      divideByZeroSnapshot,
      { 1.0, 2.0, 3.0 }
    ).status == ocl::coloragent::ExecutionStatus::invalidPolicy,
    "generic divide should reject a zero right operand"
  );

  ocl::coloragent::ColorProgram multiplyAddProgram;
  multiplyAddProgram.label = "color-program-generic-multiply-add-proof";
  multiplyAddProgram.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  multiplyAddProgram.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  multiplyAddProgram.scratchTripletCount = 2;
  ocl::coloragent::ColorProgramOperation multiplyAddRight;
  multiplyAddRight.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  multiplyAddRight.label = "multiply-add-right";
  multiplyAddRight.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  multiplyAddRight.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  multiplyAddRight.destination = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    0
  };
  multiplyAddRight.componentAffine.scale =
    appendTestTripletParameters(multiplyAddProgram, "multiply-add-right.scale", { 0.0f, 0.0f, 0.0f });
  multiplyAddRight.componentAffine.offset =
    appendTestTripletParameters(multiplyAddProgram, "multiply-add-right.offset", { 2.0f, 3.0f, 4.0f });
  multiplyAddProgram.operations.push_back(multiplyAddRight);
  ocl::coloragent::ColorProgramOperation multiplyAddAddend = multiplyAddRight;
  multiplyAddAddend.label = "multiply-add-addend";
  multiplyAddAddend.destination = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    1
  };
  multiplyAddAddend.componentAffine.scale =
    appendTestTripletParameters(multiplyAddProgram, "multiply-add-addend.scale", { 0.0f, 0.0f, 0.0f });
  multiplyAddAddend.componentAffine.offset =
    appendTestTripletParameters(multiplyAddProgram, "multiply-add-addend.offset", { 10.0f, 20.0f, 30.0f });
  multiplyAddProgram.operations.push_back(multiplyAddAddend);
  ocl::coloragent::ColorProgramOperation multiplyAdd;
  multiplyAdd.kind = ocl::coloragent::ColorProgramOperationKind::componentMultiplyAddTriplet;
  multiplyAdd.label = "generic-multiply-add";
  multiplyAdd.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  multiplyAdd.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  multiplyAdd.componentMultiplyAdd.right = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    0
  };
  multiplyAdd.componentMultiplyAdd.addend = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    1
  };
  multiplyAddProgram.operations.push_back(multiplyAdd);
  expect(ocl::coloragent::finalizeColorProgram(multiplyAddProgram).ok(),
    "generic multiply-add ColorProgram primitive should finalize");
  expect(multiplyAddProgram.identityInput.find(":right_kind=1:right=1:0:addend_kind=1:addend=1:1") != std::string::npos,
    "generic multiply-add operands should be part of ColorProgram identity input");
  const auto multiplyAddSnapshot = ocl::coloragent::captureParameterSnapshot(
    multiplyAddProgram,
    ocl::coloragent::defaultParameterBlock(multiplyAddProgram)
  );
  const auto multiplyAddResult = ocl::coloragent::executeColorProgramD50LinearXyz(
    multiplyAddProgram,
    multiplyAddSnapshot,
    { 1.0, 2.0, 3.0 }
  );
  expect(multiplyAddResult.ok(), "generic multiply-add ColorProgram primitive should execute");
  expectClose(multiplyAddResult.value.x, 12.0, 0.0,
    "generic multiply-add X should match source * right + addend");
  expectClose(multiplyAddResult.value.y, 26.0, 0.0,
    "generic multiply-add Y should match source * right + addend");
  expectClose(multiplyAddResult.value.z, 42.0, 0.0,
    "generic multiply-add Z should match source * right + addend");

  ocl::coloragent::ColorProgram invalidMultiplyAddProgram = multiplyAddProgram;
  invalidMultiplyAddProgram.identity.clear();
  invalidMultiplyAddProgram.identityInput.clear();
  invalidMultiplyAddProgram.operations[2].componentMultiplyAdd.addend.index = 100000;
  expect(!ocl::coloragent::finalizeColorProgram(invalidMultiplyAddProgram).ok(),
    "generic multiply-add should reject invalid addend refs");

  ocl::coloragent::ColorProgram scaleAroundProgram;
  scaleAroundProgram.label = "color-program-generic-scale-around-proof";
  scaleAroundProgram.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  scaleAroundProgram.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  scaleAroundProgram.scratchTripletCount = 2;
  ocl::coloragent::ColorProgramOperation scaleAroundCenter;
  scaleAroundCenter.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  scaleAroundCenter.label = "scale-around-center";
  scaleAroundCenter.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  scaleAroundCenter.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  scaleAroundCenter.destination = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    0
  };
  scaleAroundCenter.componentAffine.scale =
    appendTestTripletParameters(scaleAroundProgram, "scale-around-center.scale", { 0.0f, 0.0f, 0.0f });
  scaleAroundCenter.componentAffine.offset =
    appendTestTripletParameters(scaleAroundProgram, "scale-around-center.offset", { 10.0f, 20.0f, 30.0f });
  scaleAroundProgram.operations.push_back(scaleAroundCenter);
  ocl::coloragent::ColorProgramOperation scaleAroundFactor = scaleAroundCenter;
  scaleAroundFactor.label = "scale-around-factor";
  scaleAroundFactor.destination = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    1
  };
  scaleAroundFactor.componentAffine.scale =
    appendTestTripletParameters(scaleAroundProgram, "scale-around-factor.scale", { 0.0f, 0.0f, 0.0f });
  scaleAroundFactor.componentAffine.offset =
    appendTestTripletParameters(scaleAroundProgram, "scale-around-factor.offset", { 2.0f, 3.0f, 4.0f });
  scaleAroundProgram.operations.push_back(scaleAroundFactor);
  ocl::coloragent::ColorProgramOperation scaleAround;
  scaleAround.kind = ocl::coloragent::ColorProgramOperationKind::componentScaleAroundTriplet;
  scaleAround.label = "generic-scale-around";
  scaleAround.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  scaleAround.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  scaleAround.componentScaleAround.center = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    0
  };
  scaleAround.componentScaleAround.factor = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    1
  };
  scaleAroundProgram.operations.push_back(scaleAround);
  expect(ocl::coloragent::finalizeColorProgram(scaleAroundProgram).ok(),
    "generic scale-around ColorProgram primitive should finalize");
  expect(scaleAroundProgram.identityInput.find(":center_kind=1:center=1:0:factor_kind=1:factor=1:1") != std::string::npos,
    "generic scale-around operands should be part of ColorProgram identity input");
  const auto scaleAroundSnapshot = ocl::coloragent::captureParameterSnapshot(
    scaleAroundProgram,
    ocl::coloragent::defaultParameterBlock(scaleAroundProgram)
  );
  const auto scaleAroundResult = ocl::coloragent::executeColorProgramD50LinearXyz(
    scaleAroundProgram,
    scaleAroundSnapshot,
    { 1.0, 2.0, 3.0 }
  );
  expect(scaleAroundResult.ok(), "generic scale-around ColorProgram primitive should execute");
  expectClose(scaleAroundResult.value.x, -8.0, 0.0,
    "generic scale-around X should match center + (source - center) * factor");
  expectClose(scaleAroundResult.value.y, -34.0, 0.0,
    "generic scale-around Y should match center + (source - center) * factor");
  expectClose(scaleAroundResult.value.z, -78.0, 0.0,
    "generic scale-around Z should match center + (source - center) * factor");

  ocl::coloragent::ColorProgram invalidScaleAroundProgram = scaleAroundProgram;
  invalidScaleAroundProgram.identity.clear();
  invalidScaleAroundProgram.identityInput.clear();
  invalidScaleAroundProgram.operations[2].componentScaleAround.factor.index = 100000;
  expect(!ocl::coloragent::finalizeColorProgram(invalidScaleAroundProgram).ok(),
    "generic scale-around should reject invalid factor refs");

  ocl::coloragent::ColorProgram splatProgram;
  splatProgram.label = "color-program-generic-splat-proof";
  splatProgram.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  splatProgram.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  splatProgram.scratchTripletCount = 1;
  splatProgram.parameters.push_back({ "producer.scalar", 2.5 });
  ocl::coloragent::ColorProgramOperation splat;
  splat.kind = ocl::coloragent::ColorProgramOperationKind::scalarSplatTriplet;
  splat.label = "generic-scalar-splat";
  splat.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  splat.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  splat.outputValueKind = kTestNumericTriplet;
  splat.scalarParameter = { 0 };
  splat.destination = { ocl::coloragent::ColorProgramTripletLocation::scratch, 0 };
  splatProgram.operations.push_back(splat);
  ocl::coloragent::ColorProgramOperation splatOutput;
  splatOutput.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  splatOutput.label = "generic-scalar-splat-output";
  splatOutput.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  splatOutput.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  splatOutput.inputValueKind = kTestNumericTriplet;
  splatOutput.outputValueKind = kTestColorTriplet;
  splatOutput.source = { ocl::coloragent::ColorProgramTripletLocation::scratch, 0 };
  splatOutput.componentAffine.scale =
    appendTestTripletParameters(splatProgram, "scalar-splat-output.scale", { 1.0f, 1.0f, 1.0f });
  splatOutput.componentAffine.offset =
    appendTestTripletParameters(splatProgram, "scalar-splat-output.offset", { 0.0f, 0.0f, 0.0f });
  splatProgram.operations.push_back(splatOutput);
  expect(ocl::coloragent::finalizeColorProgram(splatProgram).ok(),
    "generic scalar-splat ColorProgram primitive should finalize");
  expect(splatProgram.identityInput.find(":scalar=0") != std::string::npos,
    "generic scalar-splat parameter ref should be part of ColorProgram identity input");
  const auto splatSnapshot =
    ocl::coloragent::captureParameterSnapshot(splatProgram, ocl::coloragent::defaultParameterBlock(splatProgram));
  const auto splatResult = ocl::coloragent::executeColorProgramD50LinearXyz(
    splatProgram,
    splatSnapshot,
    { 100.0, 200.0, 300.0 }
  );
  expect(splatResult.ok(), "generic scalar-splat ColorProgram primitive should execute");
  expectClose(splatResult.value.x, 2.5, 0.0,
    "generic scalar-splat X should match the parameter");
  expectClose(splatResult.value.y, 2.5, 0.0,
    "generic scalar-splat Y should match the parameter");
  expectClose(splatResult.value.z, 2.5, 0.0,
    "generic scalar-splat Z should match the parameter");
  ocl::coloragent::ColorProcessor splatProcessor;
  expect(ocl::coloragent::compileScalarColorProcessor(splatProgram, splatProcessor).ok(),
    "generic scalar-splat generated CPU fixture should compile");
  ocl::coloragent::GeneratedCpuSourcePackage splatGeneratedPackage;
  expect(ocl::coloragent::generateColorProcessorCpuSourcePackage(
      splatProcessor,
      splatSnapshot,
      ocl::coloragent::defaultGeneratedCpuBackendContract(),
      splatGeneratedPackage
    ).ok(),
    "generic scalar-splat generated CPU package should be produced");
  expect(splatGeneratedPackage.source.find("uniforms.s0 = params.k0") != std::string::npos,
    "generated CPU scalar splat should be prepared once as a scalar render uniform");
  expect(splatGeneratedPackage.source.find("uniforms.s0_0 = params.k0") == std::string::npos,
    "generated CPU scalar splat should not be prepared as three render-uniform lanes");
  expect(splatGeneratedPackage.source.find("float s0_0, s0_1, s0_2") == std::string::npos,
    "generated CPU scalar splat should not be declared as pixel scratch");

  ocl::coloragent::ColorProgram uniformBranchProgram;
  uniformBranchProgram.label = "color-program-generated-cpu-uniform-branch-proof";
  uniformBranchProgram.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  uniformBranchProgram.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  uniformBranchProgram.scratchTripletCount = 5;
  const auto branchAmount = appendTestParameter(uniformBranchProgram, "branch.amount", 1.0f);
  const auto branchThresholdParameter = appendTestParameter(uniformBranchProgram, "branch.threshold", 0.0f);
  const ocl::coloragent::ColorProgramTripletParameterRefs branchThreshold{{
    branchThresholdParameter,
    branchThresholdParameter,
    branchThresholdParameter
  }};
  const auto branchTrueScale =
    appendTestTripletParameters(uniformBranchProgram, "branch.true.scale", { 1.0f, 1.0f, 1.0f });
  const auto branchTrueOffset =
    appendTestTripletParameters(uniformBranchProgram, "branch.true.offset", { 0.0f, 0.0f, 0.0f });
  const auto branchFalseExponent =
    appendTestTripletParameters(uniformBranchProgram, "branch.false.exponent", { 2.0f, 2.0f, 2.0f });
  const auto branchOutputScale =
    appendTestTripletParameters(uniformBranchProgram, "branch.output.scale", { 1.0f, 1.0f, 1.0f });
  const auto branchOutputOffset =
    appendTestTripletParameters(uniformBranchProgram, "branch.output.offset", { 0.0f, 0.0f, 0.0f });
  ocl::coloragent::ColorProgramOperation branchSplat;
  branchSplat.kind = ocl::coloragent::ColorProgramOperationKind::scalarSplatTriplet;
  branchSplat.label = "generated-cpu-branch-splat";
  branchSplat.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  branchSplat.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  branchSplat.outputValueKind = kTestNumericTriplet;
  branchSplat.scalarParameter = branchAmount;
  branchSplat.destination = { ocl::coloragent::ColorProgramTripletLocation::scratch, 0 };
  uniformBranchProgram.operations.push_back(branchSplat);
  ocl::coloragent::ColorProgramOperation branchMask;
  branchMask.kind = ocl::coloragent::ColorProgramOperationKind::componentGreaterEqualTriplet;
  branchMask.label = "generated-cpu-branch-mask";
  branchMask.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  branchMask.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  branchMask.inputValueKind = kTestNumericTriplet;
  branchMask.outputValueKind = kTestMaskTriplet;
  branchMask.source = { ocl::coloragent::ColorProgramTripletLocation::scratch, 0 };
  branchMask.destination = { ocl::coloragent::ColorProgramTripletLocation::scratch, 1 };
  branchMask.componentGreaterEqual.threshold = branchThreshold;
  uniformBranchProgram.operations.push_back(branchMask);
  ocl::coloragent::ColorProgramOperation branchFalse;
  branchFalse.kind = ocl::coloragent::ColorProgramOperationKind::componentPowerTriplet;
  branchFalse.label = "generated-cpu-branch-false";
  branchFalse.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  branchFalse.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  branchFalse.destination = { ocl::coloragent::ColorProgramTripletLocation::scratch, 2 };
  branchFalse.componentPower.exponent = branchFalseExponent;
  uniformBranchProgram.operations.push_back(branchFalse);
  ocl::coloragent::ColorProgramOperation branchTrue;
  branchTrue.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  branchTrue.label = "generated-cpu-branch-true";
  branchTrue.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  branchTrue.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  branchTrue.destination = { ocl::coloragent::ColorProgramTripletLocation::scratch, 3 };
  branchTrue.componentAffine.scale = branchTrueScale;
  branchTrue.componentAffine.offset = branchTrueOffset;
  uniformBranchProgram.operations.push_back(branchTrue);
  ocl::coloragent::ColorProgramOperation branchSelect;
  branchSelect.kind = ocl::coloragent::ColorProgramOperationKind::componentSelectValueTriplet;
  branchSelect.label = "generated-cpu-uniform-branch-select";
  branchSelect.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  branchSelect.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  branchSelect.inputValueKind = kTestMaskTriplet;
  branchSelect.outputValueKind = kTestColorTriplet;
  branchSelect.source = { ocl::coloragent::ColorProgramTripletLocation::scratch, 1 };
  branchSelect.destination = { ocl::coloragent::ColorProgramTripletLocation::scratch, 4 };
  branchSelect.componentSelectValue.falseValue = { ocl::coloragent::ColorProgramTripletLocation::scratch, 2 };
  branchSelect.componentSelectValue.trueValue = { ocl::coloragent::ColorProgramTripletLocation::scratch, 3 };
  uniformBranchProgram.operations.push_back(branchSelect);
  ocl::coloragent::ColorProgramOperation branchOutput;
  branchOutput.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  branchOutput.label = "generated-cpu-branch-output";
  branchOutput.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  branchOutput.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  branchOutput.source = { ocl::coloragent::ColorProgramTripletLocation::scratch, 4 };
  branchOutput.destination = { ocl::coloragent::ColorProgramTripletLocation::current, 0 };
  branchOutput.componentAffine.scale = branchOutputScale;
  branchOutput.componentAffine.offset = branchOutputOffset;
  uniformBranchProgram.operations.push_back(branchOutput);
  expect(ocl::coloragent::finalizeColorProgram(uniformBranchProgram).ok(),
    "generated CPU uniform branch fixture should finalize");
  ocl::coloragent::ColorProcessor uniformBranchProcessor;
  expect(ocl::coloragent::compileScalarColorProcessor(uniformBranchProgram, uniformBranchProcessor).ok(),
    "generated CPU uniform branch fixture should compile");
  const auto uniformBranchSnapshot = ocl::coloragent::captureParameterSnapshot(
    uniformBranchProgram,
    ocl::coloragent::defaultParameterBlock(uniformBranchProgram)
  );
  ocl::coloragent::GeneratedCpuSourcePackage uniformBranchPackage;
  expect(ocl::coloragent::generateColorProcessorCpuSourcePackage(
      uniformBranchProcessor,
      uniformBranchSnapshot,
      ocl::coloragent::defaultGeneratedCpuBackendContract(),
      uniformBranchPackage
    ).ok(),
    "generated CPU uniform branch package should be produced");
  expect(uniformBranchPackage.source.find("if(uniforms.s1 >= 0.5f)") != std::string::npos,
    "generated CPU uniform value-select should become render-time control flow");
  expect(uniformBranchPackage.source.find("(uniforms.s1 >= 0.5f ? s3_0 : s2_0)") == std::string::npos,
    "generated CPU uniform value-select should not evaluate both branches as a ternary");
  const auto uniformBranchPosition = uniformBranchPackage.source.find("if(uniforms.s1 >= 0.5f)");
  const auto falseBranchPowerPosition = uniformBranchPackage.source.find("__builtin_powf(c0");
  expect(falseBranchPowerPosition != std::string::npos && falseBranchPowerPosition > uniformBranchPosition,
    "generated CPU branch-exclusive work should be emitted inside the uniform branch");

  ocl::coloragent::ColorProgram invalidSplatProgram = splatProgram;
  invalidSplatProgram.identity.clear();
  invalidSplatProgram.identityInput.clear();
  invalidSplatProgram.operations[0].scalarParameter.index = 100000;
  expect(!ocl::coloragent::finalizeColorProgram(invalidSplatProgram).ok(),
    "generic scalar-splat should reject invalid parameter refs");

  ocl::coloragent::ColorProgram rankProgram;
  rankProgram.label = "color-program-generic-stable-rank-proof";
  rankProgram.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  rankProgram.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  ocl::coloragent::ColorProgramOperation rank;
  rank.kind = ocl::coloragent::ColorProgramOperationKind::stableRankTriplet;
  rank.label = "generic-stable-rank";
  rank.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  rank.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  rank.outputValueKind = kTestRankTriplet;
  rankProgram.operations.push_back(rank);
  ocl::coloragent::ColorProgramOperation rankOutput;
  rankOutput.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  rankOutput.label = "generic-stable-rank-output";
  rankOutput.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  rankOutput.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  rankOutput.inputValueKind = kTestRankTriplet;
  rankOutput.outputValueKind = kTestColorTriplet;
  rankOutput.componentAffine.scale =
    appendTestTripletParameters(rankProgram, "stable-rank-output.scale", { 1.0f, 1.0f, 1.0f });
  rankOutput.componentAffine.offset =
    appendTestTripletParameters(rankProgram, "stable-rank-output.offset", { 0.0f, 0.0f, 0.0f });
  rankProgram.operations.push_back(rankOutput);
  expect(ocl::coloragent::finalizeColorProgram(rankProgram).ok(),
    "generic stable-rank ColorProgram primitive should finalize");
  const auto rankSnapshot =
    ocl::coloragent::captureParameterSnapshot(rankProgram, ocl::coloragent::defaultParameterBlock(rankProgram));
  const auto rankResult = ocl::coloragent::executeColorProgramD50LinearXyz(
    rankProgram,
    rankSnapshot,
    { 0.5, 0.5, 0.2 }
  );
  expect(rankResult.ok(), "generic stable-rank ColorProgram primitive should execute");
  expectClose(rankResult.value.x, 1.0, 0.0,
    "generic stable-rank should give red the first tied rank by channel index");
  expectClose(rankResult.value.y, 2.0, 0.0,
    "generic stable-rank should give green the second tied rank by channel index");
  expectClose(rankResult.value.z, 0.0, 0.0,
    "generic stable-rank should give blue the low rank");

  ocl::coloragent::ColorProgram swizzleProgram;
  swizzleProgram.label = "color-program-generic-swizzle-proof";
  swizzleProgram.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  swizzleProgram.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  ocl::coloragent::ColorProgramOperation swizzle;
  swizzle.kind = ocl::coloragent::ColorProgramOperationKind::componentSwizzleTriplet;
  swizzle.label = "generic-component-swizzle";
  swizzle.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  swizzle.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  swizzle.componentSwizzle.components = { 2, 1, 1 };
  swizzleProgram.operations.push_back(swizzle);
  expect(ocl::coloragent::finalizeColorProgram(swizzleProgram).ok(),
    "generic swizzle ColorProgram primitive should finalize");
  expect(swizzleProgram.identityInput.find(":components=[2,1,1]") != std::string::npos,
    "generic swizzle component order should be part of ColorProgram identity input");
  const auto swizzleSnapshot =
    ocl::coloragent::captureParameterSnapshot(swizzleProgram, ocl::coloragent::defaultParameterBlock(swizzleProgram));
  const auto swizzleResult = ocl::coloragent::executeColorProgramD50LinearXyz(
    swizzleProgram,
    swizzleSnapshot,
    { 1.0, 2.0, 3.0 }
  );
  expect(swizzleResult.ok(), "generic swizzle ColorProgram primitive should execute");
  expectClose(swizzleResult.value.x, 3.0, 0.0,
    "generic swizzle X should read the requested source component");
  expectClose(swizzleResult.value.y, 2.0, 0.0,
    "generic swizzle Y should read the requested source component");
  expectClose(swizzleResult.value.z, 2.0, 0.0,
    "generic swizzle Z should support component splat");

  ocl::coloragent::ColorProgram invalidSwizzleProgram = swizzleProgram;
  invalidSwizzleProgram.identity.clear();
  invalidSwizzleProgram.identityInput.clear();
  invalidSwizzleProgram.operations[0].componentSwizzle.components = { 0, 1, 3 };
  expect(!ocl::coloragent::finalizeColorProgram(invalidSwizzleProgram).ok(),
    "generic swizzle should reject invalid component indices");

  ocl::coloragent::ColorProgram valueSelectProgram;
  valueSelectProgram.label = "color-program-generic-value-select-proof";
  valueSelectProgram.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  valueSelectProgram.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  valueSelectProgram.scratchTripletCount = 3;
  const auto falseBranchScale =
    appendTestTripletParameters(valueSelectProgram, "value-select.false.scale", { 2.0f, 2.0f, 2.0f });
  const auto falseBranchOffset =
    appendTestTripletParameters(valueSelectProgram, "value-select.false.offset", { 0.0f, 0.0f, 0.0f });
  const auto trueBranchScale =
    appendTestTripletParameters(valueSelectProgram, "value-select.true.scale", { 3.0f, 3.0f, 3.0f });
  const auto trueBranchOffset =
    appendTestTripletParameters(valueSelectProgram, "value-select.true.offset", { 0.0f, 0.0f, 0.0f });
  const auto valueSelectThreshold =
    appendTestTripletParameters(valueSelectProgram, "value-select.mask.threshold", { 0.5f, 0.5f, 0.5f });

  ocl::coloragent::ColorProgramOperation falseBranch;
  falseBranch.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  falseBranch.label = "value-select-false-branch";
  falseBranch.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  falseBranch.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  falseBranch.destination = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    0
  };
  falseBranch.componentAffine.scale = falseBranchScale;
  falseBranch.componentAffine.offset = falseBranchOffset;
  valueSelectProgram.operations.push_back(falseBranch);

  ocl::coloragent::ColorProgramOperation trueBranch = falseBranch;
  trueBranch.label = "value-select-true-branch";
  trueBranch.destination = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    1
  };
  trueBranch.componentAffine.scale = trueBranchScale;
  trueBranch.componentAffine.offset = trueBranchOffset;
  valueSelectProgram.operations.push_back(trueBranch);

  ocl::coloragent::ColorProgramOperation valueSelectMask;
  valueSelectMask.kind = ocl::coloragent::ColorProgramOperationKind::componentGreaterEqualTriplet;
  valueSelectMask.label = "generic-value-select-mask";
  valueSelectMask.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  valueSelectMask.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  valueSelectMask.outputValueKind = kTestMaskTriplet;
  valueSelectMask.destination = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    2
  };
  valueSelectMask.componentGreaterEqual.threshold = valueSelectThreshold;
  valueSelectProgram.operations.push_back(valueSelectMask);

  ocl::coloragent::ColorProgramOperation valueSelect;
  valueSelect.kind = ocl::coloragent::ColorProgramOperationKind::componentSelectValueTriplet;
  valueSelect.label = "generic-value-select";
  valueSelect.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  valueSelect.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  valueSelect.inputValueKind = kTestMaskTriplet;
  valueSelect.outputValueKind = kTestColorTriplet;
  valueSelect.source = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    2
  };
  valueSelect.componentSelectValue.falseValue = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    0
  };
  valueSelect.componentSelectValue.trueValue = {
    ocl::coloragent::ColorProgramTripletLocation::scratch,
    1
  };
  valueSelectProgram.operations.push_back(valueSelect);
  expect(ocl::coloragent::finalizeColorProgram(valueSelectProgram).ok(),
    "generic value-select ColorProgram primitive should finalize");
  expect(valueSelectProgram.identityInput.find(":false_value=1:0:true_value=1:1") != std::string::npos,
    "generic value-select branch refs should be part of ColorProgram identity input");
  const auto valueSelectSnapshot = ocl::coloragent::captureParameterSnapshot(
    valueSelectProgram,
    ocl::coloragent::defaultParameterBlock(valueSelectProgram)
  );
  const auto valueSelectResult = ocl::coloragent::executeColorProgramD50LinearXyz(
    valueSelectProgram,
    valueSelectSnapshot,
    { 0.25, 0.5, 0.75 }
  );
  expect(valueSelectResult.ok(), "generic value-select ColorProgram primitive should execute");
  expectClose(valueSelectResult.value.x, 0.5, 0.0,
    "generic value-select X should choose the false branch");
  expectClose(valueSelectResult.value.y, 1.5, 0.0,
    "generic value-select Y should choose the true branch at the threshold");
  expectClose(valueSelectResult.value.z, 2.25, 0.0,
    "generic value-select Z should choose the true branch");

  ocl::coloragent::ColorProgram invalidValueSelectProgram = valueSelectProgram;
  invalidValueSelectProgram.identity.clear();
  invalidValueSelectProgram.identityInput.clear();
  invalidValueSelectProgram.operations[3].componentSelectValue.trueValue.index = 100000;
  expect(!ocl::coloragent::finalizeColorProgram(invalidValueSelectProgram).ok(),
    "generic value-select should reject invalid branch refs");
}

void scalarColorProgramUsesF64Parameters() {
  ocl::coloragent::ColorProgram program;
  program.label = "color-program-f64-scalar-proof";
  program.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  program.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;

  const double preciseOffset = 1.0 + std::ldexp(1.0, -52);
  const auto scale = appendTestTripletParameters(program, "affine.scale", { 1.0f, 1.0f, 1.0f });
  const auto offset = appendTestTripletParameters(program, "affine.offset", { 0.0f, 0.0f, 0.0f });
  program.parameters[offset.values[0].index].defaultValue = preciseOffset;

  ocl::coloragent::ColorProgramOperation affine;
  affine.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  affine.label = "generic-affine-f64";
  affine.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  affine.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  affine.componentAffine.scale = scale;
  affine.componentAffine.offset = offset;
  program.operations.push_back(affine);

  expect(ocl::coloragent::finalizeColorProgram(program).ok(),
    "f64 scalar ColorProgram should finalize");
  const auto snapshot =
    ocl::coloragent::captureParameterSnapshot(program, ocl::coloragent::defaultParameterBlock(program));
  const auto result = ocl::coloragent::executeColorProgramD50LinearXyz(
    program,
    snapshot,
    { 0.0, 0.0, 0.0 }
  );
  expect(result.ok(), "f64 scalar ColorProgram should execute");
  expect(result.value.x == preciseOffset,
    "scalar ColorProgram reference path should preserve double parameter values");
  expect(static_cast<float>(result.value.x) == 1.0f,
    "f64 proof value should be a value the old f32 parameter path would have lost");
}

void executesGenericComparisonPredicates() {
  using Predicate = ocl::coloragent::ColorProgramComparisonPredicate;
  for(const auto [predicate, expected] : {
    std::pair{ Predicate::greaterEqual, std::array<double, 3>{ 0.0, 1.0, 1.0 } },
    std::pair{ Predicate::greaterThan, std::array<double, 3>{ 0.0, 0.0, 1.0 } },
    std::pair{ Predicate::lessEqual, std::array<double, 3>{ 1.0, 1.0, 0.0 } },
    std::pair{ Predicate::lessThan, std::array<double, 3>{ 1.0, 0.0, 0.0 } }
  }) {
    ocl::coloragent::ColorProgram program;
    program.label = "color-program-generic-compare-proof";
    program.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
    program.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
    program.scratchTripletCount = 1;
    const auto threshold = appendTestTripletParameters(program, "compare.threshold", { 0.5f, 0.5f, 0.5f });
    const auto falseValue = appendTestTripletParameters(program, "compare.false", { 0.0f, 0.0f, 0.0f });
    const auto trueValue = appendTestTripletParameters(program, "compare.true", { 1.0f, 1.0f, 1.0f });

    ocl::coloragent::ColorProgramOperation compare;
    compare.kind = ocl::coloragent::ColorProgramOperationKind::componentGreaterEqualTriplet;
    compare.label = "generic-compare";
    compare.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
    compare.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
    compare.outputValueKind = kTestMaskTriplet;
    compare.destination = { ocl::coloragent::ColorProgramTripletLocation::scratch, 0 };
    compare.componentGreaterEqual.threshold = threshold;
    compare.componentGreaterEqual.predicate = predicate;
    program.operations.push_back(compare);

    ocl::coloragent::ColorProgramOperation select;
    select.kind = ocl::coloragent::ColorProgramOperationKind::componentSelectTriplet;
    select.label = "generic-compare-select";
    select.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
    select.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
    select.inputValueKind = kTestMaskTriplet;
    select.outputValueKind = kTestColorTriplet;
    select.source = { ocl::coloragent::ColorProgramTripletLocation::scratch, 0 };
    select.componentSelect.falseValue = falseValue;
    select.componentSelect.trueValue = trueValue;
    program.operations.push_back(select);

    expect(ocl::coloragent::finalizeColorProgram(program).ok(),
      "generic comparison predicate program should finalize");
    expect(program.identityInput.find(":predicate=") != std::string::npos,
      "generic comparison predicate should be part of ColorProgram identity input");
    const auto snapshot =
      ocl::coloragent::captureParameterSnapshot(program, ocl::coloragent::defaultParameterBlock(program));
    const auto result = ocl::coloragent::executeColorProgramD50LinearXyz(
      program,
      snapshot,
      { std::nextafter(0.5, 0.0), 0.5, std::nextafter(0.5, 1.0) }
    );
    expect(result.ok(), "generic comparison predicate program should execute");
    expectClose(result.value.x, expected[0], 0.0, "generic comparison predicate X");
    expectClose(result.value.y, expected[1], 0.0, "generic comparison predicate Y");
    expectClose(result.value.z, expected[2], 0.0, "generic comparison predicate Z");
  }
}

void executesGenericMaskAndSelectionPrimitives() {
  ocl::coloragent::ColorProgram program;
  program.label = "color-program-generic-mask-proof";
  program.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  program.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;

  const auto mixTarget = appendTestTripletParameters(program, "mix.target", { 0.8f, 0.0f, 0.5f });
  const auto mixAmount = appendTestTripletParameters(program, "mix.amount", { 0.5f, 0.25f, 1.0f });
  const auto smoothEdge0 = appendTestTripletParameters(program, "smooth.edge0", { 0.0f, 0.0f, 0.0f });
  const auto smoothEdge1 = appendTestTripletParameters(program, "smooth.edge1", { 1.0f, 1.0f, 1.0f });
  const auto compareThreshold = appendTestTripletParameters(program, "compare.threshold", { 0.5f, 0.75f, 0.5f });
  const auto selectFalse = appendTestTripletParameters(program, "select.false", { 0.1f, 0.2f, 0.3f });
  const auto selectTrue = appendTestTripletParameters(program, "select.true", { 1.1f, 1.2f, 1.3f });

  ocl::coloragent::ColorProgramOperation mix;
  mix.kind = ocl::coloragent::ColorProgramOperationKind::componentMixTriplet;
  mix.label = "generic-mix";
  mix.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  mix.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  mix.componentMix.target = mixTarget;
  mix.componentMix.amount = mixAmount;
  program.operations.push_back(mix);

  ocl::coloragent::ColorProgramOperation smoothstep;
  smoothstep.kind = ocl::coloragent::ColorProgramOperationKind::componentSmoothstepTriplet;
  smoothstep.label = "generic-smoothstep";
  smoothstep.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  smoothstep.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  smoothstep.componentSmoothstep.edge0 = smoothEdge0;
  smoothstep.componentSmoothstep.edge1 = smoothEdge1;
  program.operations.push_back(smoothstep);

  ocl::coloragent::ColorProgramOperation compare;
  compare.kind = ocl::coloragent::ColorProgramOperationKind::componentGreaterEqualTriplet;
  compare.label = "generic-compare";
  compare.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  compare.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  compare.outputValueKind = kTestMaskTriplet;
  compare.componentGreaterEqual.threshold = compareThreshold;
  program.operations.push_back(compare);

  ocl::coloragent::ColorProgramOperation select;
  select.kind = ocl::coloragent::ColorProgramOperationKind::componentSelectTriplet;
  select.label = "generic-select";
  select.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  select.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  select.inputValueKind = kTestMaskTriplet;
  select.outputValueKind = kTestColorTriplet;
  select.componentSelect.falseValue = selectFalse;
  select.componentSelect.trueValue = selectTrue;
  program.operations.push_back(select);

  expect(ocl::coloragent::finalizeColorProgram(program).ok(),
    "generic mask/select primitives should finalize");
  const auto snapshot =
    ocl::coloragent::captureParameterSnapshot(program, ocl::coloragent::defaultParameterBlock(program));
  const auto result = ocl::coloragent::executeColorProgramD50LinearXyz(
    program,
    snapshot,
    { 0.2, 0.8, 0.4 }
  );
  expect(result.ok(), "generic mask/select primitives should execute");
  expectClose(result.value.x, 1.1, 0.000001,
    "generic select X should choose true branch after compare");
  expectClose(result.value.y, 0.2, 0.000001,
    "generic select Y should choose false branch after compare");
  expectClose(result.value.z, 1.3, 0.000001,
    "generic select Z should choose true branch after compare");

  ocl::coloragent::ColorProcessor processor;
  expect(ocl::coloragent::compileScalarColorProcessor(program, processor).ok(),
    "generic mask/select primitives should compile");
  ocl::coloragent::ColorProcessorResourcePlan resources;
  expect(ocl::coloragent::describeColorProcessorResources(processor, resources).ok(),
    "generic mask/select primitives should describe resources");
  expect(resources.descriptors[0].elementCount == 4,
    "generic mask/select operation constants should expose one record per operation");

  ocl::coloragent::ParameterBlock invalidSmoothBlock =
    ocl::coloragent::defaultParameterBlock(program);
  expect(ocl::coloragent::setParameterValue(invalidSmoothBlock, program, smoothEdge1.values[0].index, 0.0f).ok(),
    "generic smoothstep proof should allow parameter mutation before execution");
  const auto invalidSmoothSnapshot =
    ocl::coloragent::captureParameterSnapshot(program, invalidSmoothBlock);
  expect(
    ocl::coloragent::executeColorProgramD50LinearXyz(
      program,
      invalidSmoothSnapshot,
      { 0.2, 0.8, 0.4 }
    ).status == ocl::coloragent::ExecutionStatus::invalidPolicy,
    "generic smoothstep should reject dynamic edge inversions"
  );

  ocl::coloragent::ColorProgram invalidRefProgram = program;
  invalidRefProgram.identity.clear();
  invalidRefProgram.identityInput.clear();
  invalidRefProgram.operations[3].componentSelect.trueValue.values[2].index = 100000;
  expect(!ocl::coloragent::finalizeColorProgram(invalidRefProgram).ok(),
    "generic select should reject invalid parameter refs");
}

void executesColorProgramScalarProof() {
  ocl::coloragent::ColorProgram program;
  program.label = "color-program-scalar-proof";
  program.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  program.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  program.parameters.push_back({ "proof.gain", 0.0f });

  ocl::coloragent::ColorProgramOperation matrix;
  matrix.kind = ocl::coloragent::ColorProgramOperationKind::matrix3x3;
  matrix.label = "proof-matrix";
  matrix.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  matrix.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  matrix.matrix.values = {
    2.0, 0.0, 0.0,
    0.0, 3.0, 0.0,
    0.0, 0.0, 4.0
  };
  program.operations.push_back(matrix);

  expect(ocl::coloragent::finalizeColorProgram(program).ok(), "ColorProgram proof should finalize");
  expect(program.identity.rfind("clp-", 0) == 0, "ColorProgram proof should expose an identity");
  expect(ocl::coloragent::validateColorProgram(program).ok(), "ColorProgram proof should validate");
  const ocl::coloragent::ColorProgramInfo info = ocl::coloragent::colorProgramInfo(program);
  expect(info.operationCount == 1, "ColorProgram info should expose operation count");
  expect(info.parameterCount == 1, "ColorProgram info should expose parameter count");
  expect(info.inputValueKind == kTestColorTriplet,
    "ColorProgram info should expose input value kind");
  expect(info.outputValueKind == kTestColorTriplet,
    "ColorProgram info should expose output value kind");
  const auto opInfo = ocl::coloragent::colorProgramOperationInfo(program, 0);
  expect(opInfo.has_value(), "ColorProgram operation info should exist");
  expect(opInfo->kind == ocl::coloragent::ColorProgramOperationKind::matrix3x3,
    "ColorProgram operation info should expose kind");
  expect(opInfo->inputValueKind == kTestColorTriplet,
    "ColorProgram operation info should expose input value kind");
  expect(opInfo->outputValueKind == kTestColorTriplet,
    "ColorProgram operation info should expose output value kind");
  const auto parameterInfo = ocl::coloragent::colorProgramParameterInfo(program, 0);
  expect(parameterInfo.has_value(), "ColorProgram parameter info should exist");
  expect(parameterInfo->name == "proof.gain", "ColorProgram parameter info should expose name");

  ocl::coloragent::ColorProgram renamedProgram = program;
  renamedProgram.identity.clear();
  renamedProgram.identityInput.clear();
  renamedProgram.label = "renamed-diagnostic-label";
  renamedProgram.operations[0].label = "renamed-operation-label";
  renamedProgram.parameters[0].name = "renamed.parameter";
  expect(ocl::coloragent::finalizeColorProgram(renamedProgram).ok(),
    "renamed diagnostic ColorProgram proof should finalize");
  expect(renamedProgram.identity == program.identity,
    "ColorProgram semantic identity should exclude diagnostic labels and parameter names");

  ocl::coloragent::ColorProgram unknownOperation = program;
  unknownOperation.identity.clear();
  unknownOperation.identityInput.clear();
  unknownOperation.operations[0].kind =
    static_cast<ocl::coloragent::ColorProgramOperationKind>(0xffffffffu);
  expect(!ocl::coloragent::finalizeColorProgram(unknownOperation).ok(),
    "ColorProgram validation should reject unknown operation kinds");

  ocl::coloragent::ColorProgram unknownDomain = program;
  unknownDomain.identity.clear();
  unknownDomain.identityInput.clear();
  unknownDomain.operations[0].inputDomain =
    static_cast<ocl::coloragent::ColorProgramDomain>(0xffffffffu);
  expect(!ocl::coloragent::finalizeColorProgram(unknownDomain).ok(),
    "ColorProgram validation should reject unknown operation domains");

  ocl::coloragent::ColorProgram unknownValueKind = program;
  unknownValueKind.identity.clear();
  unknownValueKind.identityInput.clear();
  unknownValueKind.operations[0].inputValueKind =
    static_cast<ocl::coloragent::ColorProgramValueKind>(0xffffffffu);
  expect(!ocl::coloragent::finalizeColorProgram(unknownValueKind).ok(),
    "ColorProgram validation should reject unknown operation value kinds");

  ocl::coloragent::ColorProgram unknownCurveKind;
  unknownCurveKind.label = "unknown-transfer-curve-kind-proof";
  unknownCurveKind.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  unknownCurveKind.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  ocl::coloragent::ColorProgramOperation transfer;
  transfer.kind = ocl::coloragent::ColorProgramOperationKind::transferDecodeTriplet;
  transfer.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  transfer.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  transfer.transferCurves[0].kind = static_cast<ocl::coloragent::ToneCurveKind>(0xffffffffu);
  unknownCurveKind.operations.push_back(transfer);
  expect(!ocl::coloragent::finalizeColorProgram(unknownCurveKind).ok(),
    "ColorProgram validation should reject unknown transfer curve kinds");

  ocl::coloragent::ParameterBlock block = ocl::coloragent::defaultParameterBlock(program);
  expect(block.values.size() == 1, "ColorProgram proof should create default parameter storage");
  const ocl::coloragent::ParameterSnapshot snapshot =
    ocl::coloragent::captureParameterSnapshot(program, block);
  expect(snapshot.identity.rfind("cps-", 0) == 0, "ColorProgram snapshot should expose an identity");

  const auto result = ocl::coloragent::executeColorProgramD50LinearXyz(
    program,
    snapshot,
    { 0.1, 0.2, 0.3 }
  );
  expect(result.ok(), "ColorProgram proof should execute through scalar f32");
  expectClose(result.value.x, 0.2, 0.000001, "ColorProgram proof X should match matrix result");
  expectClose(result.value.y, 0.6, 0.000001, "ColorProgram proof Y should match matrix result");
  expectClose(result.value.z, 1.2, 0.000001, "ColorProgram proof Z should match matrix result");

  const std::string topologyIdentity = program.identity;
  expect(ocl::coloragent::setParameterValue(block, program, 0, 1.0f).ok(),
    "ColorProgram proof should update parameter storage");
  expect(program.identity == topologyIdentity, "ColorProgram parameter update must not alter topology identity");
  const auto invalidation = ocl::coloragent::classifyColorProgramParameterChange(program, 0);
  expect(invalidation.kind == ocl::coloragent::ColorProgramInvalidationKind::parameterUpdate,
    "ColorProgram parameter changes should classify as parameter-only updates");
  const auto topologyInvalidation = ocl::coloragent::classifyColorProgramTopologyChange(program);
  expect(topologyInvalidation.kind == ocl::coloragent::ColorProgramInvalidationKind::topologyRecompile,
    "ColorProgram topology changes should classify as recompiles");
  const ocl::coloragent::ParameterSnapshot changedSnapshot =
    ocl::coloragent::captureParameterSnapshot(program, block);
  expect(changedSnapshot.identity != snapshot.identity, "ColorProgram parameter snapshot should track values");

  ocl::coloragent::FinalizedColorProgram finalizedProgram;
  expect(ocl::coloragent::finalizeColorProgram(program, finalizedProgram).ok(),
    "ColorProgram proof should finalize into immutable execution state");
  expect(finalizedProgram.identity == program.identity,
    "FinalizedColorProgram should carry the authored semantic identity");
  expect(finalizedProgram.operationConstantByteOffsets.size() == program.operations.size(),
    "FinalizedColorProgram should carry operation constant offsets");
  expect(finalizedProgram.scratchTripletDescriptors.size() == program.scratchTripletCount,
    "FinalizedColorProgram should carry resolved scratch layout");
  expect(finalizedProgram.operationConstantsByteLength > 0,
    "FinalizedColorProgram should carry operation constant byte length");
  expect(finalizedProgram.parameterBufferByteLength == sizeof(float),
    "FinalizedColorProgram should carry logical parameter buffer size");
  ocl::coloragent::ColorProgram mutatedAfterFinalization = program;
  mutatedAfterFinalization.operations[0].matrix.values[0] = 99.0;
  const auto finalizedResult = ocl::coloragent::executeColorProgramD50LinearXyz(
    finalizedProgram,
    changedSnapshot,
    { 0.1, 0.2, 0.3 }
  );
  const auto mutatedDirectResult = ocl::coloragent::executeColorProgramD50LinearXyz(
    mutatedAfterFinalization,
    changedSnapshot,
    { 0.1, 0.2, 0.3 }
  );
  expect(finalizedResult.ok(), "FinalizedColorProgram proof should execute");
  expect(mutatedDirectResult.ok(), "mutated direct ColorProgram proof should execute");
  expect(
    ocl::coloragent::executeColorProgramD50LinearXyz(
      ocl::coloragent::FinalizedColorProgram{},
      changedSnapshot,
      { 0.1, 0.2, 0.3 }
    ).status == ocl::coloragent::ExecutionStatus::invalidPolicy,
    "FinalizedColorProgram execution should reject empty finalized envelopes"
  );
  expectClose(finalizedResult.value.x, 0.2, 0.000001,
    "FinalizedColorProgram execution should use the finalized matrix");
  expect(mutatedDirectResult.value.x != finalizedResult.value.x,
    "direct mutable ColorProgram execution should reflect later source mutation");

  ocl::coloragent::ColorProcessor processor;
  expect(ocl::coloragent::compileScalarColorProcessor(program, processor).ok(),
    "ColorProgram proof should compile a scalar processor");
  expect(processor.identity.rfind("cpr-", 0) == 0, "ColorProgram processor should expose an identity");
  expect(processor.finalizedProgram.identity == program.identity,
    "ColorProcessor should retain finalized authored identity");
  expect(processor.finalizedPhysicalProgram.identity == program.identity,
    "ColorProcessor should retain finalized physical identity");
  const auto processorResult = ocl::coloragent::executeColorProcessorD50LinearXyz(
    processor,
    changedSnapshot,
    { 0.1, 0.2, 0.3 }
  );
  expect(processorResult.ok(), "ColorProgram processor should execute");
  expectClose(processorResult.value.x, result.value.x, 0.000001,
    "ColorProgram processor X should match direct execution");
  const std::string compiledProcessorIdentity = processor.identity;
  processor.program.operations[0].matrix.values[0] = 123.0;
  processor.physicalProgram.operations[0].matrix.values[0] = 456.0;
  const auto processorAfterMutationResult = ocl::coloragent::executeColorProcessorD50LinearXyz(
    processor,
    changedSnapshot,
    { 0.1, 0.2, 0.3 }
  );
  expect(processorAfterMutationResult.ok(), "ColorProgram processor should execute after shadow mutation");
  expectClose(processorAfterMutationResult.value.x, processorResult.value.x, 0.000001,
    "ColorProcessor execution should use finalized physical state after shadow mutation");
  expect(processor.identity == compiledProcessorIdentity,
    "ColorProcessor identity should survive shadow program mutation");

  ocl::coloragent::ColorProcessorResourcePlan resources;
  expect(ocl::coloragent::describeColorProcessorResources(processor, resources).ok(),
    "ColorProgram processor should describe resources");
  expect(resources.identity.rfind("crp-", 0) == 0, "ColorProgram resource plan should expose identity");
  expect(resources.descriptors.size() == 2, "ColorProgram proof should expose operation and parameter resources");
  expect(resources.descriptors[0].kind == ocl::coloragent::ColorProcessorResourceKind::operationConstantsBuffer,
    "ColorProgram proof first resource should be operation constants");
  expect(resources.descriptors[0].bindingIndex == 0,
    "ColorProgram operation constants should bind first");
  expect(resources.descriptors[0].updateKind == ocl::coloragent::ColorProcessorResourceUpdateKind::topologyStatic,
    "ColorProgram operation constants should rebuild only with topology");
  expect(resources.descriptors[0].elementCount == 1,
    "ColorProgram operation constants should expose one element per operation");
  expect(resources.descriptors[0].byteLength > 0,
    "ColorProgram operation constants should reserve GPU bytes");
  expect(resources.descriptors[1].kind == ocl::coloragent::ColorProcessorResourceKind::parameterBuffer,
    "ColorProgram proof second resource should be parameter buffer");
  expect(resources.descriptors[1].bindingIndex == 1,
    "ColorProgram parameter buffer should bind after operation constants");
  expect(resources.descriptors[1].valueType == ocl::coloragent::ColorProcessorResourceValueType::f32,
    "ColorProgram parameter buffer should expose f32 values");
  expect(resources.descriptors[1].updateKind == ocl::coloragent::ColorProcessorResourceUpdateKind::parameterUpdate,
    "ColorProgram parameter buffer should support parameter-only updates");
  expect(resources.descriptors[1].elementCount == 1,
    "ColorProgram parameter buffer should expose parameter count");
  expect(resources.descriptors[1].elementByteStride == sizeof(float),
    "ColorProgram parameter buffer should expose f32 stride");
  ocl::coloragent::ColorProcessorResourcePayloadSet payloads;
  expect(ocl::coloragent::materializeColorProcessorResources(processor, changedSnapshot, payloads).ok(),
    "ColorProgram processor resources should materialize");
  expect(payloads.planIdentity == resources.identity,
    "ColorProgram resource payload set should bind to the descriptor plan identity");
  expect(payloads.payloads.size() == resources.descriptors.size(),
    "ColorProgram resource payload count should match descriptors");
  for(std::size_t index = 0; index < resources.descriptors.size(); ++index) {
    expect(payloads.payloads[index].descriptorIdentity == resources.descriptors[index].identity,
      "ColorProgram payload identity should match descriptor identity");
    expect(payloads.payloads[index].bytes.size() == resources.descriptors[index].byteLength,
      "ColorProgram payload byte length should match descriptor");
  }
  expect(payloads.payloads[0].bytes.size() >= 64,
    "ColorProgram operation payload should include the matrix record");
  expect(payloads.payloads[0].bytes[0] == 1,
    "ColorProgram operation payload should start with matrix operation kind");
  expect(resources.operationLayouts.size() == 1,
    "ColorProgram proof should expose one operation layout");
  expect(resources.operationLayouts[0].byteOffset == 0,
    "ColorProgram operation layout should start at the beginning of the constants buffer");
  expect(resources.operationLayouts[0].byteLength == resources.descriptors[0].byteLength,
    "ColorProgram operation layout should span the only operation record");
  expect(readLeU32(payloads.payloads[0].bytes, resources.operationLayouts[0].byteOffset) ==
      static_cast<std::uint32_t>(ocl::coloragent::ColorProgramOperationKind::matrix3x3),
    "ColorProgram operation constants should decode the operation kind");
  expect(readLeU32(payloads.payloads[0].bytes, resources.operationLayouts[0].byteOffset + 4) ==
      static_cast<std::uint32_t>(ocl::coloragent::ColorProgramDomain::d50LinearXyz),
    "ColorProgram operation constants should decode the input domain");
  expect(readLeU32(payloads.payloads[0].bytes, resources.operationLayouts[0].byteOffset + 12) ==
      static_cast<std::uint32_t>(ocl::coloragent::ColorProgramValueKind::colorTriplet),
    "ColorProgram operation constants should decode the input value kind");
  expectClose(readLeF32(payloads.payloads[0].bytes, resources.operationLayouts[0].byteOffset + 40),
    2.0, 0.0, "ColorProgram operation constants should decode the first matrix value");
  expect(payloads.payloads[1].bytes.size() == sizeof(float),
    "ColorProgram parameter payload should carry one f32");
  expect(payloads.payloads[1].bytes[0] == 0 && payloads.payloads[1].bytes[1] == 0 &&
      payloads.payloads[1].bytes[2] == 128 && payloads.payloads[1].bytes[3] == 63,
    "ColorProgram parameter payload should encode the changed snapshot value");
  std::vector<std::uint8_t> resourceExport;
  ocl::coloragent::ColorProcessorResourceExportMetadata exportMetadata;
  exportMetadata.executableSourceIdentity = "cxs-test";
  exportMetadata.authoredLinkedProgramIdentity = "phl-test";
  exportMetadata.normalizedPhosExecutableIdentity = "phe-test";
  exportMetadata.authoredModuleIdentities = { "phm-test" };
  exportMetadata.workingContextIdentity = "phc-test";
  exportMetadata.contextSnapshotIdentity = "phx-test";
  expect(ocl::coloragent::encodeColorProcessorResourceExportMessagePack(
      processor,
      changedSnapshot,
      resourceExport,
      exportMetadata
    ).ok(),
    "ColorProgram processor resources should export as MessagePack");
  const auto decodedExport = ocl::resource::decodeMessagePack(resourceExport);
  const auto* schema = decodedExport.field("schema");
  expect(schema && schema->type == ocl::resource::MessagePackValueType::string,
    "ColorProgram resource export should carry a schema");
  expect(schema->string == "opencolorlab.coloragent.resource-export.v1",
    "ColorProgram resource export should use the ColorAgent schema");
  const auto* resourcePlanIdentity = decodedExport.field("resource_plan_identity");
  expect(resourcePlanIdentity && resourcePlanIdentity->type == ocl::resource::MessagePackValueType::string,
    "ColorProgram resource export should carry the resource plan identity");
  expect(resourcePlanIdentity->string == resources.identity,
    "ColorProgram resource export should bind the resource plan identity");
  const auto* executableIdentity = decodedExport.field("normalized_phos_executable_identity");
  expect(executableIdentity && executableIdentity->type == ocl::resource::MessagePackValueType::string,
    "ColorProgram resource export should carry the normalized Phos executable identity");
  expect(executableIdentity->string == "phe-test",
    "ColorProgram resource export should bind the normalized Phos executable identity");
  const auto* executableSourceIdentity = decodedExport.field("executable_source_identity");
  expect(executableSourceIdentity && executableSourceIdentity->type == ocl::resource::MessagePackValueType::string,
    "ColorProgram resource export should carry the executable source identity");
  expect(executableSourceIdentity->string == "cxs-test",
    "ColorProgram resource export should bind the executable source identity");
  const auto* contextSnapshotIdentity = decodedExport.field("context_snapshot_identity");
  expect(contextSnapshotIdentity && contextSnapshotIdentity->type == ocl::resource::MessagePackValueType::string,
    "ColorProgram resource export should carry the context snapshot identity");
  expect(contextSnapshotIdentity->string == "phx-test",
    "ColorProgram resource export should bind the context snapshot identity");
  const auto* operationLayouts = decodedExport.field("operation_layouts");
  expect(operationLayouts && operationLayouts->type == ocl::resource::MessagePackValueType::array,
    "ColorProgram resource export should carry operation layouts");
  expect(operationLayouts->array.size() == resources.operationLayouts.size(),
    "ColorProgram resource export operation layouts should match the resource plan");
  expect(!operationLayouts->array.empty() &&
      operationLayouts->array[0].type == ocl::resource::MessagePackValueType::map,
    "ColorProgram resource export operation layout entries should be maps");
  const auto* operationLabel = operationLayouts->array[0].field("operation_label");
  expect(operationLabel && operationLabel->type == ocl::resource::MessagePackValueType::string,
    "ColorProgram resource export operation layout should carry the operation label");
  expect(operationLabel->string == resources.operationLayouts[0].operationLabel,
    "ColorProgram resource export operation label should match the resource plan");
  const auto* operationPhase = operationLayouts->array[0].field("operation_phase");
  expect(operationPhase && operationPhase->type == ocl::resource::MessagePackValueType::string,
    "ColorProgram resource export operation layout should carry the operation phase");
  expect(operationPhase->string == resources.operationLayouts[0].operationPhase,
    "ColorProgram resource export operation phase should match the resource plan");
  const auto* descriptors = decodedExport.field("descriptors");
  expect(descriptors && descriptors->type == ocl::resource::MessagePackValueType::array,
    "ColorProgram resource export should carry descriptors");
  expect(descriptors->array.size() == resources.descriptors.size(),
    "ColorProgram resource export descriptors should match the resource plan");
  const auto* payloadBytes = decodedExport.field("payload_bytes");
  expect(payloadBytes && payloadBytes->type == ocl::resource::MessagePackValueType::binary,
    "ColorProgram resource export should carry concatenated payload bytes");
  std::size_t expectedPayloadBytes = 0;
  for(const auto& payload : payloads.payloads) {
    expectedPayloadBytes += payload.bytes.size();
  }
  expect(payloadBytes->binary.size() == expectedPayloadBytes,
    "ColorProgram resource export payload bytes should match materialized resources");
  const auto* valueProgram = decodedExport.field("value_program");
  expect(valueProgram && valueProgram->type == ocl::resource::MessagePackValueType::map,
    "ColorProgram resource export should carry a value program");
  const auto* valueProgramSchema = valueProgram->field("schema");
  expect(valueProgramSchema &&
      valueProgramSchema->type == ocl::resource::MessagePackValueType::string,
    "ColorProgram value program export should carry a schema");
  expect(valueProgramSchema->string == "opencolorlab.coloragent.value-program.v0",
    "ColorProgram value program export should use the value-program schema");
  const auto* valueProgramIdentity = valueProgram->field("identity");
  expect(valueProgramIdentity &&
      valueProgramIdentity->type == ocl::resource::MessagePackValueType::string,
    "ColorProgram value program export should carry an identity");
  expect(valueProgramIdentity->string.rfind("cgv-", 0) == 0,
    "ColorProgram value program identity should use the cgv prefix");
  const auto* topLevelValueProgramIdentity = decodedExport.field("value_program_identity");
  expect(topLevelValueProgramIdentity &&
      topLevelValueProgramIdentity->type == ocl::resource::MessagePackValueType::string,
    "ColorProgram resource export should carry top-level value program identity");
  expect(topLevelValueProgramIdentity->string == valueProgramIdentity->string,
    "ColorProgram resource export top-level value program identity should match nested payload");
  const auto* topLevelValueProgramOperationCount =
    decodedExport.field("value_program_operation_count");
  expect(topLevelValueProgramOperationCount &&
      topLevelValueProgramOperationCount->type == ocl::resource::MessagePackValueType::unsignedInteger,
    "ColorProgram resource export should carry top-level value program operation count");
  const auto* valueProgramValues = valueProgram->field("values");
  expect(valueProgramValues && valueProgramValues->type == ocl::resource::MessagePackValueType::array,
    "ColorProgram value program export should carry values");
  expect(valueProgramValues->array.size() == resources.operationLayouts.size() + 1,
    "ColorProgram value program should define input plus one value per operation");
  const auto* valueProgramOperations = valueProgram->field("operations");
  expect(valueProgramOperations &&
      valueProgramOperations->type == ocl::resource::MessagePackValueType::array,
    "ColorProgram value program export should carry operations");
  expect(valueProgramOperations->array.size() == resources.operationLayouts.size(),
    "ColorProgram value program should carry one operation per resource layout");
  expect(topLevelValueProgramOperationCount->unsignedInteger == valueProgramOperations->array.size(),
    "ColorProgram resource export top-level value program operation count should match nested payload");

  std::vector<std::uint8_t> resourceExportCbor;
  expect(ocl::coloragent::encodeColorProcessorResourceExportCbor(
      processor,
      changedSnapshot,
      resourceExportCbor,
      exportMetadata
    ).ok(),
    "ColorProgram processor resources should export as deterministic CBOR");
  const auto decodedCborExport = ocl::resource::decodeDeterministicCbor(resourceExportCbor);
  const auto* cborSchema = decodedCborExport.field("schema");
  expect(cborSchema && cborSchema->type == ocl::resource::MessagePackValueType::string,
    "CBOR ColorProgram resource export should carry a schema");
  expect(cborSchema->string == "opencolorlab.coloragent.resource-export.v1",
    "CBOR ColorProgram resource export should use the ColorAgent schema");
  const auto* cborResourcePlanIdentity = decodedCborExport.field("resource_plan_identity");
  expect(cborResourcePlanIdentity &&
      cborResourcePlanIdentity->type == ocl::resource::MessagePackValueType::string,
    "CBOR ColorProgram resource export should carry the resource plan identity");
  expect(cborResourcePlanIdentity->string == resources.identity,
    "CBOR ColorProgram resource export should bind the resource plan identity");
  const auto* cborValueProgram = decodedCborExport.field("value_program");
  expect(cborValueProgram && cborValueProgram->type == ocl::resource::MessagePackValueType::map,
    "CBOR ColorProgram resource export should carry a value program");
  const auto* cborPayloadBytes = decodedCborExport.field("payload_bytes");
  expect(cborPayloadBytes && cborPayloadBytes->type == ocl::resource::MessagePackValueType::binary,
    "CBOR ColorProgram resource export should carry concatenated payload bytes");
  expect(cborPayloadBytes->binary.size() == expectedPayloadBytes,
    "CBOR ColorProgram resource export payload bytes should match materialized resources");

  ocl::coloragent::ColorProcessorGpuExecutable gpuExecutable;
  expect(ocl::coloragent::compileColorProcessorGpuExecutable(
      processor,
      changedSnapshot,
      gpuExecutable,
      exportMetadata
    ).ok(),
    "ColorProgram GPU executable should describe the compiler-boundary artifact");
  expect(gpuExecutable.identity.rfind("cge-", 0) == 0,
    "ColorProgram GPU executable should carry a cge identity");
  expect(gpuExecutable.bindingStateIdentity.rfind("cgb-", 0) == 0,
    "ColorProgram GPU binding state should carry a cgb identity");
  expect(gpuExecutable.normalizedPhosExecutableIdentity == "phe-test",
    "ColorProgram GPU executable should bind the normalized Phos executable identity");
  expect(gpuExecutable.executableSourceIdentity == "cxs-test",
    "ColorProgram GPU executable should bind the executable source identity");
  std::vector<std::uint8_t> gpuExecutableExport;
  expect(ocl::coloragent::encodeColorProcessorGpuExecutableMessagePack(
      processor,
      changedSnapshot,
      gpuExecutableExport,
      exportMetadata
    ).ok(),
    "ColorProgram GPU executable should export as MessagePack");
  const auto decodedExecutable = ocl::resource::decodeMessagePack(gpuExecutableExport);
  const auto* executableSchema = decodedExecutable.field("schema");
  expect(executableSchema && executableSchema->type == ocl::resource::MessagePackValueType::string,
    "ColorProgram GPU executable export should carry a schema");
  expect(executableSchema->string == "opencolorlab.coloragent.gpu-executable.v0",
    "ColorProgram GPU executable export should use the GPU executable schema");
  const auto* gpuExecutableIdentity = decodedExecutable.field("gpu_executable_identity");
  expect(gpuExecutableIdentity && gpuExecutableIdentity->type == ocl::resource::MessagePackValueType::string,
    "ColorProgram GPU executable export should carry the executable identity");
  expect(gpuExecutableIdentity->string == gpuExecutable.identity,
    "ColorProgram GPU executable export should bind the executable identity");
  const auto* gpuBindingStateIdentity = decodedExecutable.field("gpu_binding_state_identity");
  expect(gpuBindingStateIdentity && gpuBindingStateIdentity->type == ocl::resource::MessagePackValueType::string,
    "ColorProgram GPU executable export should carry the binding-state identity");
  expect(gpuBindingStateIdentity->string == gpuExecutable.bindingStateIdentity,
    "ColorProgram GPU executable export should bind the binding-state identity");
  expect(decodedExecutable.field("generated_gpu_compile_target_identity") == nullptr,
    "ColorAgent core should not export a generated Metal compile target");
  expect(decodedExecutable.field("generated_gpu_execution_backend") == nullptr,
    "ColorAgent core should not select the generated Metal backend");

  std::vector<std::uint8_t> gpuExecutableExportCbor;
  expect(ocl::coloragent::encodeColorProcessorGpuExecutableCbor(
      processor,
      changedSnapshot,
      gpuExecutableExportCbor,
      exportMetadata
    ).ok(),
    "ColorProgram GPU executable should export as deterministic CBOR");
  const auto decodedExecutableCbor = ocl::resource::decodeDeterministicCbor(gpuExecutableExportCbor);
  const auto* executableCborSchema = decodedExecutableCbor.field("schema");
  expect(executableCborSchema &&
      executableCborSchema->type == ocl::resource::MessagePackValueType::string,
    "CBOR ColorProgram GPU executable export should carry a schema");
  expect(executableCborSchema->string == "opencolorlab.coloragent.gpu-executable.v0",
    "CBOR ColorProgram GPU executable export should use the GPU executable schema");
  const auto* gpuExecutableCborIdentity = decodedExecutableCbor.field("gpu_executable_identity");
  expect(gpuExecutableCborIdentity &&
      gpuExecutableCborIdentity->type == ocl::resource::MessagePackValueType::string,
    "CBOR ColorProgram GPU executable export should carry the executable identity");
  expect(gpuExecutableCborIdentity->string == gpuExecutable.identity,
    "CBOR ColorProgram GPU executable export should bind the executable identity");
  const auto* gpuBindingStateCborIdentity = decodedExecutableCbor.field("gpu_binding_state_identity");
  expect(gpuBindingStateCborIdentity &&
      gpuBindingStateCborIdentity->type == ocl::resource::MessagePackValueType::string,
    "CBOR ColorProgram GPU executable export should carry the binding-state identity");
  expect(gpuBindingStateCborIdentity->string == gpuExecutable.bindingStateIdentity,
    "CBOR ColorProgram GPU executable export should bind the binding-state identity");

  std::array<float, 12> sourcePixels{
    0.1f, 0.2f, 0.3f,
    0.3f, 0.2f, 0.1f,
    0.4f, 0.5f, 0.6f,
    0.6f, 0.5f, 0.4f
  };
  std::array<float, 12> destinationPixels{};
  ocl::coloragent::PixelFormat d50F32;
  d50F32.width = 2;
  d50F32.height = 2;
  d50F32.bitDepth = 32;
  d50F32.sampleStorage = ocl::coloragent::SampleStorage::f32;
  d50F32.channelLayout = ocl::coloragent::ChannelLayout::rgb;
  ocl::coloragent::BufferView sourceView;
  sourceView.data = sourcePixels.data();
  sourceView.byteLength = sizeof(sourcePixels);
  sourceView.pixelStride = sizeof(float) * 3;
  sourceView.rowStride = sizeof(float) * 3 * 2;
  sourceView.width = 2;
  sourceView.height = 2;
  sourceView.format = d50F32;
  ocl::coloragent::BufferView destinationView = sourceView;
  destinationView.data = destinationPixels.data();
  destinationView.byteLength = sizeof(destinationPixels);
  const auto fullBufferExecution = ocl::coloragent::executeColorProgramD50LinearXyzBuffer(
    program,
    changedSnapshot,
    sourceView,
    destinationView
  );
  expect(fullBufferExecution.ok(), "ColorProgram BufferView execution should run synchronously");
  expect(fullBufferExecution.report.transformProgramIdentity == program.identity,
    "ColorProgram BufferView report should expose program identity");
  expect(fullBufferExecution.report.parameterSnapshotIdentity == changedSnapshot.identity,
    "ColorProgram BufferView report should expose immutable snapshot identity");
  expectClose(destinationPixels[0], 0.2, 0.000001, "ColorProgram BufferView first X should match");
  expectClose(destinationPixels[1], 0.6, 0.000001, "ColorProgram BufferView first Y should match");
  expectClose(destinationPixels[2], 1.2, 0.000001, "ColorProgram BufferView first Z should match");

  std::array<float, 27> tiledOutput{};
  ocl::coloragent::PixelFormat d50F32Wide = d50F32;
  d50F32Wide.width = 3;
  d50F32Wide.height = 3;
  ocl::coloragent::BufferView tiledDestination;
  tiledDestination.data = tiledOutput.data();
  tiledDestination.byteLength = sizeof(tiledOutput);
  tiledDestination.pixelStride = sizeof(float) * 3;
  tiledDestination.rowStride = sizeof(float) * 3 * 3;
  tiledDestination.width = 3;
  tiledDestination.height = 3;
  tiledDestination.format = d50F32Wide;
  const auto tileExecution = ocl::coloragent::executeColorProgramD50LinearXyzTile(
    program,
    changedSnapshot,
    sourceView,
    tiledDestination,
    {
      1,
      0,
      1,
      1,
      1,
      2
    }
  );
  expect(tileExecution.ok(), "ColorProgram tile execution should run synchronously");
  expect(tileExecution.report.parameterSnapshotIdentity == changedSnapshot.identity,
    "ColorProgram tile report should expose immutable snapshot identity");
  const std::size_t firstTiledPixel = (1 * 3 + 1) * 3;
  expectClose(tiledOutput[firstTiledPixel], 0.6, 0.000001,
    "ColorProgram tile should write non-zero destination X");
  expectClose(tiledOutput[firstTiledPixel + 1], 0.6, 0.000001,
    "ColorProgram tile should write non-zero destination Y");
  expectClose(tiledOutput[firstTiledPixel + 2], 0.4, 0.000001,
    "ColorProgram tile should write non-zero destination Z");
  const auto invalidTileExecution = ocl::coloragent::executeColorProgramD50LinearXyzTile(
    program,
    changedSnapshot,
    sourceView,
    tiledDestination,
    {
      1,
      1,
      0,
      0,
      2,
      2
    }
  );
  expect(invalidTileExecution.status == ocl::coloragent::ExecutionStatus::invalidBuffer,
    "ColorProgram tile execution should reject out-of-bounds source tiles");
  ocl::coloragent::ParameterBlock secondBlock = block;
  expect(ocl::coloragent::setParameterValue(secondBlock, program, 0, 2.0f).ok(),
    "ColorProgram proof should update a second parameter block");
  const auto secondSnapshot = ocl::coloragent::captureParameterSnapshot(program, secondBlock);
  std::array<float, 12> secondDestinationPixels{};
  ocl::coloragent::BufferView secondDestinationView = destinationView;
  secondDestinationView.data = secondDestinationPixels.data();
  secondDestinationView.byteLength = sizeof(secondDestinationPixels);
  const auto secondExecution = ocl::coloragent::executeColorProgramD50LinearXyzTile(
    program,
    secondSnapshot,
    sourceView,
    secondDestinationView,
    {
      0,
      0,
      0,
      0,
      1,
      1
    }
  );
  expect(secondExecution.ok(), "ColorProgram second tile execution should run");
  expect(secondExecution.report.parameterSnapshotIdentity == secondSnapshot.identity,
    "ColorProgram tile caller can detect a changed snapshot identity");
  expect(secondExecution.report.parameterSnapshotIdentity != tileExecution.report.parameterSnapshotIdentity,
    "ColorProgram tile report should distinguish snapshot changes between calls");

  ocl::coloragent::ColorProgram optimizable;
  optimizable.label = "color-program-optimizer-proof";
  optimizable.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  optimizable.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  optimizable.parameters.push_back({ "unused.proof", 0.0f });
  ocl::coloragent::ColorProgramOperation identityMatrix = matrix;
  identityMatrix.label = "same-domain-identity";
  identityMatrix.matrix.values = {
    1.0, 0.0, 0.0,
    0.0, 1.0, 0.0,
    0.0, 0.0, 1.0
  };
  optimizable.operations.push_back(identityMatrix);
  ocl::coloragent::ColorProgramOperation firstMatrix = matrix;
  firstMatrix.label = "first-matrix";
  firstMatrix.matrix.values = {
    2.0, 0.0, 0.0,
    0.0, 3.0, 0.0,
    0.0, 0.0, 4.0
  };
  optimizable.operations.push_back(firstMatrix);
  ocl::coloragent::ColorProgramOperation secondMatrix = matrix;
  secondMatrix.label = "second-matrix";
  secondMatrix.matrix.values = {
    0.5, 0.0, 0.0,
    0.0, 0.25, 0.0,
    0.0, 0.0, 0.125
  };
  optimizable.operations.push_back(secondMatrix);
  ocl::coloragent::ColorProgramOperation encode;
  encode.kind = ocl::coloragent::ColorProgramOperationKind::transferEncodeTriplet;
  encode.label = "cancel-encode";
  encode.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  encode.outputDomain = ocl::coloragent::ColorProgramDomain::resolvedEncodedRgb;
  optimizable.operations.push_back(encode);
  ocl::coloragent::ColorProgramOperation decode;
  decode.kind = ocl::coloragent::ColorProgramOperationKind::transferDecodeTriplet;
  decode.label = "cancel-decode";
  decode.inputDomain = ocl::coloragent::ColorProgramDomain::resolvedEncodedRgb;
  decode.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  optimizable.operations.push_back(decode);
  expect(ocl::coloragent::finalizeColorProgram(optimizable).ok(),
    "optimizable ColorProgram should finalize");
  const auto optimizerSnapshot = ocl::coloragent::captureParameterSnapshot(
    optimizable,
    ocl::coloragent::defaultParameterBlock(optimizable)
  );
  const auto authoredOptimizerResult = ocl::coloragent::executeColorProgramD50LinearXyz(
    optimizable,
    optimizerSnapshot,
    { 0.4, 0.6, 0.8 }
  );
  expect(authoredOptimizerResult.ok(), "authored optimizer proof should execute");
  ocl::coloragent::ColorProcessor referenceProcessor;
  expect(ocl::coloragent::compileScalarColorProcessor(optimizable, referenceProcessor).ok(),
    "optimizable ColorProgram should compile");
  expect(referenceProcessor.program.identity == optimizable.identity,
    "processor should retain authored ColorProgram identity");
  expect(!referenceProcessor.optimized, "strict/reference processor should not optimize");
  expect(referenceProcessor.physicalProgram.identity == optimizable.identity,
    "strict/reference physical program should preserve the authored identity");
  expect(referenceProcessor.physicalProgram.operations.size() == optimizable.operations.size(),
    "strict/reference processor should preserve the authored operation topology");
  ocl::coloragent::ExecutionPolicy boundedPolicy;
  boundedPolicy.precision = ocl::coloragent::ExecutionPrecision::fast;
  boundedPolicy.conformance = ocl::coloragent::ExecutionConformance::bounded;
  ocl::coloragent::ColorProcessor boundedProcessor;
  expect(ocl::coloragent::compileScalarColorProcessor(
      optimizable,
      boundedProcessor,
      boundedPolicy
    ).ok(),
    "ColorProcessor should compile a bounded physical program");
  expect(boundedProcessor.program.identity == optimizable.identity,
    "bounded processor should retain authored ColorProgram identity");
  expect(boundedProcessor.optimized,
    "bounded processor should report physical optimization when topology changes");
  expect(boundedProcessor.physicalProgram.identity != optimizable.identity,
    "bounded processor should expose a distinct physical ColorProgram identity");
  expect(boundedProcessor.physicalProgram.operations.size() == 3,
    "bounded processor should remove identity matrices and fuse adjacent matrices");
  expect(boundedProcessor.physicalProgram.operations[0].kind == ocl::coloragent::ColorProgramOperationKind::matrix3x3,
    "bounded processor should keep the fused matrix as the first physical operation");
  expectClose(boundedProcessor.physicalProgram.operations[0].matrix.values[0], 1.0, 0.0,
    "bounded processor fused matrix should preserve red scale");
  expectClose(boundedProcessor.physicalProgram.operations[0].matrix.values[4], 0.75, 0.0,
    "bounded processor fused matrix should preserve green scale");
  expectClose(boundedProcessor.physicalProgram.operations[0].matrix.values[8], 0.5, 0.0,
    "bounded processor fused matrix should preserve blue scale");
  ocl::coloragent::ColorProgram identityOnly;
  identityOnly.label = "identity-only-physical-proof";
  identityOnly.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  identityOnly.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  identityOnly.operations.push_back(identityMatrix);
  expect(ocl::coloragent::finalizeColorProgram(identityOnly).ok(),
    "identity-only ColorProgram should finalize");
  ocl::coloragent::ColorProcessor identityOnlyProcessor;
  expect(ocl::coloragent::compileScalarColorProcessor(
      identityOnly,
      identityOnlyProcessor,
      boundedPolicy
    ).ok(),
    "bounded identity-only processor should compile");
  expect(!identityOnlyProcessor.optimized,
    "bounded identity-only processor should preserve the only executable operation");
  expect(identityOnlyProcessor.physicalProgram.operations.size() == 1,
    "bounded identity-only processor should keep one physical operation");
  const auto referenceProcessorResult = ocl::coloragent::executeColorProcessorD50LinearXyz(
    referenceProcessor,
    optimizerSnapshot,
    { 0.4, 0.6, 0.8 }
  );
  expect(referenceProcessorResult.ok(), "strict/reference processor should execute");
  expectClose(referenceProcessorResult.value.x, authoredOptimizerResult.value.x, 0.000001,
    "strict/reference processor X should match authored scalar execution");
  expectClose(referenceProcessorResult.value.y, authoredOptimizerResult.value.y, 0.000001,
    "strict/reference processor Y should match authored scalar execution");
  expectClose(referenceProcessorResult.value.z, authoredOptimizerResult.value.z, 0.000001,
    "strict/reference processor Z should match authored scalar execution");
  const auto boundedProcessorResult = ocl::coloragent::executeColorProcessorD50LinearXyz(
    boundedProcessor,
    optimizerSnapshot,
    { 0.4, 0.6, 0.8 }
  );
  expect(boundedProcessorResult.ok(), "bounded processor should execute");
  expectClose(boundedProcessorResult.value.x, authoredOptimizerResult.value.x, 0.0,
    "bounded processor X should match this exact diagonal proof");
  expectClose(boundedProcessorResult.value.y, authoredOptimizerResult.value.y, 0.0,
    "bounded processor Y should match this exact diagonal proof");
  expectClose(boundedProcessorResult.value.z, authoredOptimizerResult.value.z, 0.0,
    "bounded processor Z should match this exact diagonal proof");
  ocl::coloragent::ColorProcessorResourcePlan referenceResources;
  expect(ocl::coloragent::describeColorProcessorResources(referenceProcessor, referenceResources).ok(),
    "strict/reference processor should describe physical resources");
  expect(referenceResources.authoredProgramIdentity == optimizable.identity,
    "strict/reference resources should bind authored identity");
  expect(referenceResources.physicalProgramIdentity == referenceProcessor.physicalProgram.identity,
    "strict/reference resources should bind physical identity");
  expect(referenceResources.operationLayouts.size() == optimizable.operations.size(),
    "strict/reference resources should expose one operation layout per physical operation");
  expect(referenceResources.descriptors[0].elementCount == optimizable.operations.size(),
    "strict/reference operation resource should expose the authored operation count");
  expect(referenceResources.descriptors[0].byteLength ==
      referenceResources.operationLayouts.back().byteOffset +
      referenceResources.operationLayouts.back().byteLength,
    "strict/reference operation layouts should span the operation constants buffer");
  ocl::coloragent::ColorProcessorResourcePlan boundedResources;
  expect(ocl::coloragent::describeColorProcessorResources(boundedProcessor, boundedResources).ok(),
    "bounded processor should describe physical resources");
  expect(boundedResources.authoredProgramIdentity == optimizable.identity,
    "bounded resources should retain authored identity");
  expect(boundedResources.physicalProgramIdentity == boundedProcessor.physicalProgram.identity,
    "bounded resources should bind physical identity");
  expect(boundedResources.operationLayouts.size() == boundedProcessor.physicalProgram.operations.size(),
    "bounded resources should expose physical operation layouts");
  expect(boundedResources.descriptors[0].elementCount == boundedProcessor.physicalProgram.operations.size(),
    "bounded operation resource should expose physical operation count");
  expect(boundedResources.descriptors[0].byteLength <
      referenceResources.descriptors[0].byteLength,
    "bounded operation constants should shrink after physical optimization");
  ocl::coloragent::ColorProcessorResourcePayloadSet boundedPayloads;
  expect(ocl::coloragent::materializeColorProcessorResources(
      boundedProcessor,
      optimizerSnapshot,
      boundedPayloads
    ).ok(),
    "bounded processor resources should materialize");
  expect(boundedPayloads.payloads[0].bytes.size() == boundedResources.descriptors[0].byteLength,
    "bounded operation constants should match the resource descriptor byte length");
  expect(readLeU32(boundedPayloads.payloads[0].bytes, boundedResources.operationLayouts[0].byteOffset) ==
      static_cast<std::uint32_t>(ocl::coloragent::ColorProgramOperationKind::matrix3x3),
    "bounded operation constants should decode the fused matrix operation kind");
  expectClose(readLeF32(
      boundedPayloads.payloads[0].bytes,
      boundedResources.operationLayouts[0].byteOffset + 40
    ), 1.0, 0.0,
    "bounded operation constants should decode fused red scale");
  expectClose(readLeF32(
      boundedPayloads.payloads[0].bytes,
      boundedResources.operationLayouts[0].byteOffset + 56
    ), 0.75, 0.0,
    "bounded operation constants should decode fused green scale");
  expectClose(readLeF32(
      boundedPayloads.payloads[0].bytes,
      boundedResources.operationLayouts[0].byteOffset + 72
    ), 0.5, 0.0,
    "bounded operation constants should decode fused blue scale");
  ocl::coloragent::ExecutionReport referenceConformance;
  expect(
    ocl::coloragent::describeColorProcessorConformance(
      referenceProcessor,
      optimizerSnapshot,
      referenceConformance
    ).ok(),
    "strict/reference processor should describe conformance binding"
  );
  expect(referenceConformance.transformProgramIdentity == optimizable.identity,
    "conformance report should bind the authored ColorProgram identity");
  expect(referenceConformance.physicalProgramIdentity == referenceProcessor.physicalProgram.identity,
    "conformance report should bind the executed physical ColorProgram identity");
  expect(referenceConformance.colorProcessorIdentity == referenceProcessor.identity,
    "conformance report should bind the ColorProcessor identity");
  expect(referenceConformance.parameterSnapshotIdentity == optimizerSnapshot.identity,
    "conformance report should bind the ParameterSnapshot identity");
  expect(referenceConformance.resourcePlanIdentity == referenceResources.identity,
    "conformance report should bind the processor resource plan identity");
  expect(referenceConformance.numericPolicy == "scalar-f64-reference",
    "conformance report should declare the scalar numeric policy");
  expect(
    referenceConformance.resourceDescriptorIdentities.size() == referenceResources.descriptors.size(),
    "conformance report should bind every resource descriptor identity"
  );
  expect(
    referenceConformance.resourceDescriptorIdentities[0] == referenceResources.descriptors[0].identity,
    "conformance report should bind the operation resource descriptor identity"
  );
  ocl::coloragent::ExecutionReport boundedConformance;
  expect(
    ocl::coloragent::describeColorProcessorConformance(
      boundedProcessor,
      optimizerSnapshot,
      boundedConformance
    ).ok(),
    "bounded processor should describe conformance binding"
  );
  expect(boundedConformance.transformProgramIdentity == optimizable.identity,
    "bounded conformance should bind authored ColorProgram identity");
  expect(boundedConformance.physicalProgramIdentity == boundedProcessor.physicalProgram.identity,
    "bounded conformance should bind physical ColorProgram identity");
  expect(boundedConformance.resourcePlanIdentity == boundedResources.identity,
    "bounded conformance should bind the bounded resource plan identity");
  expect(boundedConformance.conformance == "bounded",
    "bounded conformance should declare bounded execution");
  expect(boundedConformance.numericPolicy == "scalar-f64-bounded-physical",
    "bounded conformance should declare bounded numeric policy");
  ocl::coloragent::ExecutionReport staleConformance;
  auto staleSnapshot = optimizerSnapshot;
  staleSnapshot.values.push_back(1.0f);
  expect(
    !ocl::coloragent::describeColorProcessorConformance(
      referenceProcessor,
      staleSnapshot,
      staleConformance
    ).ok(),
    "conformance report should reject a stale ParameterSnapshot layout"
  );
}

void transferTableCurvesMaterializePhysicalResources() {
  ocl::coloragent::ColorProgram program;
  program.label = "table-transfer-resource-proof";
  program.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  program.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  ocl::coloragent::ColorProgramOperation decode;
  decode.kind = ocl::coloragent::ColorProgramOperationKind::transferDecodeTriplet;
  decode.label = "table-decode";
  decode.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  decode.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  for(auto& curve : decode.transferCurves) {
    curve.kind = ocl::coloragent::ToneCurveKind::table;
    curve.table = { 0.0, 0.25, 1.0 };
  }
  program.operations.push_back(decode);
  expect(ocl::coloragent::finalizeColorProgram(program).ok(),
    "table transfer ColorProgram should finalize");
  expect(program.operations[0].transferCurves[0].tableEntryCount == 3,
    "table transfer finalization should derive table entry counts");

  const auto snapshot = ocl::coloragent::captureParameterSnapshot(
    program,
    ocl::coloragent::defaultParameterBlock(program)
  );
  const auto authoredResult = ocl::coloragent::executeColorProgramD50LinearXyz(
    program,
    snapshot,
    { 0.75, 0.25, 0.5 }
  );
  expect(authoredResult.ok(), "authored table transfer should execute");
  expectClose(authoredResult.value.x, 0.625, 0.0, "authored table X should interpolate");
  expectClose(authoredResult.value.y, 0.125, 0.0, "authored table Y should interpolate");
  expectClose(authoredResult.value.z, 0.25, 0.0, "authored table Z should interpolate");

  ocl::coloragent::ExecutionPolicy boundedPolicy;
  boundedPolicy.precision = ocl::coloragent::ExecutionPrecision::fast;
  boundedPolicy.conformance = ocl::coloragent::ExecutionConformance::bounded;
  ocl::coloragent::ColorProcessor processor;
  expect(ocl::coloragent::compileScalarColorProcessor(program, processor, boundedPolicy).ok(),
    "bounded processor should compile table transfer physical resources");
  expect(processor.optimized,
    "table transfer processor should report physical resource specialization");
  expect(processor.physicalProgram.resources.size() == 1,
    "table transfer physical program should expose one resource buffer");
  expect(processor.physicalProgram.operations[0].resourceIndex == 0,
    "table transfer operation should point at the physical table resource");

  const auto processorResult = ocl::coloragent::executeColorProcessorD50LinearXyz(
    processor,
    snapshot,
    { 0.75, 0.25, 0.5 }
  );
  expect(processorResult.ok(), "bounded table transfer processor should execute");
  expectClose(processorResult.value.x, authoredResult.value.x, 0.0,
    "bounded table transfer X should match authored scalar");
  expectClose(processorResult.value.y, authoredResult.value.y, 0.0,
    "bounded table transfer Y should match authored scalar");
  expectClose(processorResult.value.z, authoredResult.value.z, 0.0,
    "bounded table transfer Z should match authored scalar");

  ocl::coloragent::ColorProcessorResourcePlan resources;
  expect(ocl::coloragent::describeColorProcessorResources(processor, resources).ok(),
    "table transfer processor should describe physical resources");
  expect(resources.descriptors.size() == 3,
    "table transfer resources should include operation, parameter and table buffers");
  expect(resources.descriptors[2].kind == ocl::coloragent::ColorProcessorResourceKind::dataBuffer,
    "table transfer physical table should export as a data buffer");
  expect(resources.descriptors[2].bindingIndex == 2,
    "table transfer physical table should bind after fixed buffers");
  expect(resources.descriptors[2].elementCount == 9,
    "table transfer physical table should contain three channel tables");

  ocl::coloragent::ColorProcessorResourcePayloadSet payloads;
  expect(ocl::coloragent::materializeColorProcessorResources(processor, snapshot, payloads).ok(),
    "table transfer physical resources should materialize");
  expect(payloads.payloads.size() == resources.descriptors.size(),
    "table transfer payloads should match descriptors");
  expect(readLeU32(payloads.payloads[0].bytes, 20) == 0,
    "table transfer operation constants should carry resource index zero");
  expect(readLeU32(payloads.payloads[0].bytes, 48) == 3,
    "table transfer operation constants should carry red table count");
  expect(readLeU32(payloads.payloads[0].bytes, 96) == 3,
    "table transfer operation constants should carry green table count");
  expect(readLeU32(payloads.payloads[0].bytes, 144) == 3,
    "table transfer operation constants should carry blue table count");
  expectClose(readLeF32(payloads.payloads[2].bytes, 0), 0.0, 0.0,
    "table transfer payload should carry first table sample");
  expectClose(readLeF32(payloads.payloads[2].bytes, 4), 0.25, 0.0,
    "table transfer payload should carry second table sample");
  expectClose(readLeF32(payloads.payloads[2].bytes, 8), 1.0, 0.0,
    "table transfer payload should carry third table sample");
}

ocl::coloragent::ColorProgram clut3dColorProgram(
  ocl::coloragent::ColorProgramInterpolation interpolation
) {
  ocl::coloragent::ColorProgram program;
  program.label = "clut3d-resource-proof";
  program.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  program.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  ocl::coloragent::ColorProgramResource resource;
  resource.kind = ocl::coloragent::ColorProgramResourceKind::f32Buffer;
  resource.label = "proof-clut3d";
  resource.f32Values = {
    0.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 0.0f,
    1.0f, 1.0f, 1.0f
  };
  program.resources.push_back(std::move(resource));

  ocl::coloragent::ColorProgramOperation clut;
  clut.kind = ocl::coloragent::ColorProgramOperationKind::clut3dTriplet;
  clut.label = "sample-3d-clut";
  clut.semanticPhase = "proof-clut";
  clut.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  clut.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  clut.clut3d.gridPoints = { 2, 2, 2 };
  clut.clut3d.interpolation = interpolation;
  clut.resourceIndex = 0;
  program.operations.push_back(clut);
  return program;
}

void clut3dColorProgramExecutesAndExportsSymbolicResource() {
  ocl::coloragent::ColorProgram tetrahedralProgram =
    clut3dColorProgram(ocl::coloragent::ColorProgramInterpolation::tetrahedral);
  expect(ocl::coloragent::finalizeColorProgram(tetrahedralProgram).ok(),
    "3D CLUT ColorProgram should finalize");
  const auto snapshot = ocl::coloragent::captureParameterSnapshot(
    tetrahedralProgram,
    ocl::coloragent::defaultParameterBlock(tetrahedralProgram)
  );
  const auto tetrahedral = ocl::coloragent::executeColorProgramD50LinearXyz(
    tetrahedralProgram,
    snapshot,
    { 0.6, 0.3, 0.2 }
  );
  expect(tetrahedral.ok(), "tetrahedral 3D CLUT ColorProgram should execute");
  expectClose(tetrahedral.value.x, 0.2, 0.0000001,
    "tetrahedral 3D CLUT red should follow selected tetrahedron");
  expectClose(tetrahedral.value.y, 0.2, 0.0000001,
    "tetrahedral 3D CLUT green should follow selected tetrahedron");
  expectClose(tetrahedral.value.z, 0.2, 0.0000001,
    "tetrahedral 3D CLUT blue should follow selected tetrahedron");

  ocl::coloragent::ColorProgram linearProgram =
    clut3dColorProgram(ocl::coloragent::ColorProgramInterpolation::linear);
  const auto linearSnapshot = ocl::coloragent::captureParameterSnapshot(
    linearProgram,
    ocl::coloragent::defaultParameterBlock(linearProgram)
  );
  const auto linear = ocl::coloragent::executeColorProgramD50LinearXyz(
    linearProgram,
    linearSnapshot,
    { 0.6, 0.3, 0.2 }
  );
  expect(linear.ok(), "linear 3D CLUT ColorProgram should execute");
  expectClose(linear.value.x, 0.036, 0.0000001,
    "linear 3D CLUT red should use trilinear corner weight");
  expectClose(linear.value.y, 0.036, 0.0000001,
    "linear 3D CLUT green should use trilinear corner weight");
  expectClose(linear.value.z, 0.036, 0.0000001,
    "linear 3D CLUT blue should use trilinear corner weight");

  ocl::coloragent::ExecutionPolicy boundedPolicy;
  boundedPolicy.precision = ocl::coloragent::ExecutionPrecision::fast;
  boundedPolicy.conformance = ocl::coloragent::ExecutionConformance::bounded;
  ocl::coloragent::ColorProcessor processor;
  expect(ocl::coloragent::compileScalarColorProcessor(tetrahedralProgram, processor, boundedPolicy).ok(),
    "bounded processor should compile a 3D CLUT ColorProgram");

  std::array<float, 18> sourcePixels{
    0.6f, 0.3f, 0.2f,
    1.0f, 1.0f, 1.0f,
    0.0f, 0.0f, 0.0f,
    0.6f, 0.3f, 0.2f,
    1.0f, 1.0f, 1.0f,
    0.0f, 0.0f, 0.0f
  };
  std::array<float, 18> destinationPixels{};
  ocl::coloragent::PixelFormat d50F32;
  d50F32.width = 3;
  d50F32.height = 2;
  d50F32.bitDepth = 32;
  d50F32.sampleStorage = ocl::coloragent::SampleStorage::f32;
  d50F32.channelLayout = ocl::coloragent::ChannelLayout::rgb;
  ocl::coloragent::BufferView sourceView;
  sourceView.data = sourcePixels.data();
  sourceView.byteLength = sizeof(sourcePixels);
  sourceView.pixelStride = sizeof(float) * 3;
  sourceView.rowStride = sizeof(float) * 3 * 3;
  sourceView.width = 3;
  sourceView.height = 2;
  sourceView.format = d50F32;
  ocl::coloragent::BufferView destinationView = sourceView;
  destinationView.data = destinationPixels.data();
  destinationView.byteLength = sizeof(destinationPixels);
  const ocl::coloragent::ExecutionResult tileResult =
    ocl::coloragent::executeColorProgramD50LinearXyzBuffer(
      processor.finalizedPhysicalProgram,
      snapshot,
      sourceView,
      destinationView,
      boundedPolicy
    );
  expect(tileResult.ok(), "bounded 3D CLUT BufferView execution should complete");
  expect(tileResult.report.numericPolicy == "scalar-f32-bounded-physical",
    "bounded 3D CLUT execution should report the bounded f32 physical policy");
  expectClose(destinationPixels[0], 0.2, 0.0000001,
    "bounded 3D CLUT first pixel red should match scalar execution");
  expectClose(destinationPixels[3], 1.0, 0.0000001,
    "bounded 3D CLUT should sample the white corner exactly");
  expectClose(destinationPixels[6], 0.0, 0.0000001,
    "bounded 3D CLUT should sample the black corner exactly");

  ocl::coloragent::ColorProcessorResourcePlan resources;
  expect(ocl::coloragent::describeColorProcessorResources(processor, resources).ok(),
    "3D CLUT processor should describe symbolic resources");
  expect(resources.descriptors.size() == 3,
    "3D CLUT resources should include operation constants, parameters and CLUT data");
  expect(resources.descriptors[2].kind == ocl::coloragent::ColorProcessorResourceKind::dataBuffer,
    "3D CLUT should export as a symbolic data-buffer resource");
  expect(resources.descriptors[2].elementCount == 24,
    "3D CLUT resource descriptor should expose the table element count");

  ocl::coloragent::ColorProcessorResourcePayloadSet payloads;
  expect(ocl::coloragent::materializeColorProcessorResources(processor, snapshot, payloads).ok(),
    "3D CLUT resources should materialize for export");
  expect(readLeU32(payloads.payloads[0].bytes, 20) == 0,
    "3D CLUT operation constants should carry resource index zero");
  expect(readLeU32(payloads.payloads[0].bytes, 40) == 2 &&
      readLeU32(payloads.payloads[0].bytes, 44) == 2 &&
      readLeU32(payloads.payloads[0].bytes, 48) == 2,
    "3D CLUT operation constants should carry grid dimensions");
  expect(readLeU32(payloads.payloads[0].bytes, 52) ==
      static_cast<std::uint32_t>(ocl::coloragent::ColorProgramInterpolation::tetrahedral),
    "3D CLUT operation constants should carry interpolation policy");
  expectClose(readLeF32(payloads.payloads[2].bytes, 92), 1.0, 0.0,
    "3D CLUT payload should carry the final white-corner sample");

  std::vector<std::uint8_t> resourceExport;
  expect(ocl::coloragent::encodeColorProcessorResourceExportCbor(
      processor,
      snapshot,
      resourceExport
    ).ok(),
    "3D CLUT resources should export through the symbolic ColorAgent envelope");
  const auto decoded = ocl::resource::decodeDeterministicCbor(resourceExport);
  expect(decoded.field("gpu_executable_identity") == nullptr,
    "3D CLUT resource export should not assign a GPU executable identity");
}

ocl::coloragent::ColorProgram makeRuntimeAffineProgram(
  ocl::coloragent::ColorProgramParameterBindingKind bindingKind =
    ocl::coloragent::ColorProgramParameterBindingKind::runtime
) {
  ocl::coloragent::ColorProgram program;
  program.label = "runtime-affine-program";
  program.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  program.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  const auto scale = appendTestTripletParameters(program, "runtime.scale", { 2.0f, 3.0f, 4.0f }, bindingKind);
  const auto offset = appendTestTripletParameters(program, "runtime.offset", { 0.1f, 0.2f, 0.3f }, bindingKind);
  ocl::coloragent::ColorProgramOperation affine;
  affine.kind = ocl::coloragent::ColorProgramOperationKind::componentAffineTriplet;
  affine.label = "runtime-affine";
  affine.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  affine.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  affine.componentAffine.scale = scale;
  affine.componentAffine.offset = offset;
  program.operations.push_back(affine);
  expect(ocl::coloragent::finalizeColorProgram(program).ok(),
    "runtime affine ColorProgram should finalize");
  return program;
}

ocl::coloragent::ColorProgram makeRuntimePowerProgram() {
  ocl::coloragent::ColorProgram program;
  program.label = "runtime-power-program";
  program.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  program.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  const auto exponent = appendTestTripletParameters(program, "runtime.power.exponent", { 1.4f, 1.4f, 1.4f },
    ocl::coloragent::ColorProgramParameterBindingKind::constant);
  ocl::coloragent::ColorProgramOperation power;
  power.kind = ocl::coloragent::ColorProgramOperationKind::componentPowerTriplet;
  power.label = "runtime-power";
  power.inputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  power.outputDomain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  power.componentPower.exponent = exponent;
  program.operations.push_back(power);
  expect(ocl::coloragent::finalizeColorProgram(program).ok(),
    "runtime power ColorProgram should finalize");
  return program;
}

void colorProgramParameterBindingKindsDefineValueSemantics() {
  const ocl::coloragent::ColorProgram runtimeProgram = makeRuntimeAffineProgram();
  ocl::coloragent::ColorProgram changedRuntime = runtimeProgram;
  changedRuntime.identity.clear();
  changedRuntime.identityInput.clear();
  changedRuntime.parameters[0].defaultValue = 9.0;
  expect(ocl::coloragent::finalizeColorProgram(changedRuntime).ok(),
    "runtime parameter value mutation should finalize");
  expect(
    changedRuntime.identity == runtimeProgram.identity,
    "runtime parameter defaults should not affect ColorProgram semantic identity"
  );

  const ocl::coloragent::ColorProgram constantProgram = makeRuntimeAffineProgram(
    ocl::coloragent::ColorProgramParameterBindingKind::constant
  );
  ocl::coloragent::ColorProgram changedConstant = constantProgram;
  changedConstant.identity.clear();
  changedConstant.identityInput.clear();
  changedConstant.parameters[0].defaultValue = 9.0;
  expect(ocl::coloragent::finalizeColorProgram(changedConstant).ok(),
    "constant parameter value mutation should finalize");
  expect(
    changedConstant.identity != constantProgram.identity,
    "constant parameter values should affect ColorProgram semantic identity"
  );
}

void describesGeneratedCpuCompileTargetAndSourceArtifact() {
  const ocl::coloragent::ColorProgram program = makeRuntimeAffineProgram();
  ocl::coloragent::ColorProcessor processor;
  expect(ocl::coloragent::compileScalarColorProcessor(program, processor).ok(),
    "generated CPU target fixture should compile a ColorProcessor");

  auto contract = ocl::coloragent::defaultGeneratedCpuBackendContract();
  contract.compilerIdentity = "unit-test-compiler";
  contract.sourceAbi = "unit-test-source-abi";
  contract.scheduleIdentity = "unit-test-schedule";

  ocl::coloragent::GeneratedCpuSchedulePlan schedulePlan;
  expect(ocl::coloragent::describeGeneratedCpuSchedulePlan(contract, schedulePlan).ok(),
    "generated CPU schedule plan should be described by ColorAgent");
  expect(schedulePlan.identity.rfind("ccs-", 0) == 0,
    "generated CPU schedule plan should have a schedule identity");
  expect(schedulePlan.scheduleIdentity == "unit-test-schedule",
    "generated CPU schedule plan should preserve the requested schedule identity");
  expect(schedulePlan.mathContractIdentity == "coloragent.cpu.math.strict-f32-libm.v0",
    "generated CPU schedule plan should preserve the default strict math contract");
  expect(schedulePlan.vectorWidth == 1,
    "generated CPU schedule plan should describe the current scalar vector width");
  ocl::coloragent::GeneratedCpuSchedulePlan repeatedSchedulePlan;
  expect(ocl::coloragent::describeGeneratedCpuSchedulePlan(contract, repeatedSchedulePlan).ok(),
    "generated CPU schedule plan should be reproducible");
  expect(repeatedSchedulePlan.identity == schedulePlan.identity,
    "generated CPU schedule plan identity should be stable");

  ocl::coloragent::GeneratedCpuCompileTarget target;
  expect(ocl::coloragent::describeColorProcessorGeneratedCpuCompileTarget(processor, contract, target).ok(),
    "generated CPU target should be described by ColorAgent");
  expect(target.identity.rfind("cct-", 0) == 0,
    "generated CPU compile target should have a target identity");
  expect(target.valueProgramIdentity.rfind("cgv-", 0) == 0,
    "generated CPU compile target should bind a ValueProgram identity");
  expect(target.parameterLayoutIdentity.rfind("crs-", 0) == 0,
    "generated CPU compile target should bind a parameter layout identity");
  expect(target.schedulePlan.identity == schedulePlan.identity,
    "generated CPU compile target should bind the schedule plan identity");
  expect(target.contract.compilerIdentity == "unit-test-compiler",
    "generated CPU compile target should preserve the backend contract");

  const std::string source = "extern \"C\" int generated() { return 0; }\n";
  const std::vector<std::uint8_t> sourceBytes(source.begin(), source.end());
  ocl::coloragent::GeneratedCpuSourceArtifact artifact;
  expect(ocl::coloragent::describeGeneratedCpuSourceArtifact(target, sourceBytes, artifact).ok(),
    "generated CPU source artifact should be described by ColorAgent");
  expect(artifact.identity.rfind("ccn-", 0) == 0,
    "generated CPU source artifact should have a native artifact identity");
  expect(artifact.compileTargetIdentity == target.identity,
    "generated CPU source artifact should reference its compile target");

  ocl::coloragent::GeneratedCpuSourceArtifact repeated;
  expect(ocl::coloragent::describeGeneratedCpuSourceArtifact(target, sourceBytes, repeated).ok(),
    "generated CPU source artifact should be reproducible");
  expect(repeated.identity == artifact.identity,
    "generated CPU source artifact identity should be stable for the same target and source bytes");

  const std::string changedSource = "extern \"C\" int generated() { return 1; }\n";
  const std::vector<std::uint8_t> changedSourceBytes(changedSource.begin(), changedSource.end());
  ocl::coloragent::GeneratedCpuSourceArtifact changed;
  expect(ocl::coloragent::describeGeneratedCpuSourceArtifact(target, changedSourceBytes, changed).ok(),
    "changed generated CPU source artifact should be describable");
  expect(changed.identity != artifact.identity,
    "generated CPU source artifact identity should change with source bytes");

  const auto snapshot = ocl::coloragent::captureParameterSnapshot(
    program,
    ocl::coloragent::defaultParameterBlock(program)
  );
  ocl::coloragent::GeneratedCpuSourcePackage package;
  expect(ocl::coloragent::generateColorProcessorCpuSourcePackage(processor, snapshot, contract, package).ok(),
    "generated CPU source package should be produced by ColorAgent");
  expect(package.compileTarget.identity == target.identity,
    "generated CPU source package should preserve the compile target identity");
  expect(package.sourceArtifact.identity.rfind("ccn-", 0) == 0,
    "generated CPU source package should carry a source artifact identity");
  expect(package.sourceArtifact.compileTargetIdentity == target.identity,
    "generated CPU source package artifact should reference the compile target");
  expect(package.executedOperationCount == 1,
    "generated CPU source package should report the executable operation count");
  expect(package.source.find("ocl_phos_cpu_native_render") != std::string::npos,
    "generated CPU source package should carry the native C entry point");
  expect(package.source.find("params.k0") != std::string::npos,
    "generated CPU source package should hoist parameter reads through a params struct");
  expect(package.source.find("ocl_phos_cpu_native_render_u16_rgb_interleaved") != std::string::npos,
    "generated CPU source package should carry the fixed RGB16 interleaved entry point");
  expect(package.source.find("ocl_phos_cpu_native_uniform_byte_size") != std::string::npos,
    "generated CPU source package should expose the prepared-uniform byte size");
  expect(package.source.find("ocl_phos_cpu_native_prepare_uniforms_bytes") != std::string::npos,
    "generated CPU source package should expose prepared-uniform binding");
  expect(package.source.find("ocl_phos_cpu_native_render_u16_rgb_interleaved_prepared") != std::string::npos,
    "generated CPU source package should expose a prepared RGB16 interleaved entry point");
  expect(package.source.find("ocl_phos_cpu_native_render_u8_rgb_interleaved_prepared") != std::string::npos,
    "generated CPU source package should expose a prepared RGB8 interleaved entry point");

  ocl::coloragent::ParameterBlock changedRuntimeBlock =
    ocl::coloragent::defaultParameterBlock(program);
  expect(ocl::coloragent::setParameterValue(changedRuntimeBlock, program, 0, 7.0).ok(),
    "runtime parameter should be updated for source package identity test");
  const auto changedRuntimeSnapshot =
    ocl::coloragent::captureParameterSnapshot(program, changedRuntimeBlock);
  expect(changedRuntimeSnapshot.identity != snapshot.identity,
    "changed runtime parameter should produce a new parameter snapshot");
  ocl::coloragent::GeneratedCpuSourcePackage changedRuntimePackage;
  expect(ocl::coloragent::generateColorProcessorCpuSourcePackage(
      processor,
      changedRuntimeSnapshot,
      contract,
      changedRuntimePackage
    ).ok(),
    "generated CPU source package should accept changed runtime parameters");
  expect(changedRuntimePackage.compileTarget.identity == package.compileTarget.identity,
    "runtime parameter changes should not change generated CPU compile target identity");
  expect(changedRuntimePackage.sourceArtifact.identity == package.sourceArtifact.identity,
    "runtime parameter changes should not change generated CPU source artifact identity");
  expect(changedRuntimePackage.source == package.source,
    "runtime parameter changes should not rewrite generated CPU source");

  auto changedScheduleContract = contract;
  changedScheduleContract.scheduleIdentity = "unit-test-schedule-vector";
  ocl::coloragent::GeneratedCpuCompileTarget changedScheduleTarget;
  expect(ocl::coloragent::describeColorProcessorGeneratedCpuCompileTarget(
      processor,
      changedScheduleContract,
      changedScheduleTarget
    ).ok(),
    "changed generated CPU schedule target should be described");
  expect(changedScheduleTarget.schedulePlan.identity != target.schedulePlan.identity,
    "changed generated CPU schedule should change schedule plan identity");
  expect(changedScheduleTarget.identity != target.identity,
    "changed generated CPU schedule should change compile target identity");

  auto unrolledScheduleContract = contract;
  unrolledScheduleContract.scheduleIdentity = "coloragent.cpu.scalar-unrolled4-pixel-loop.v0";
  ocl::coloragent::GeneratedCpuSchedulePlan unrolledSchedulePlan;
  expect(ocl::coloragent::describeGeneratedCpuSchedulePlan(unrolledScheduleContract, unrolledSchedulePlan).ok(),
    "generated CPU unrolled schedule plan should be described");
  expect(unrolledSchedulePlan.vectorWidth == 4,
    "generated CPU unrolled schedule should describe vector width four");
  expect(unrolledSchedulePlan.identity != schedulePlan.identity,
    "generated CPU unrolled schedule should have a distinct schedule identity");
  ocl::coloragent::GeneratedCpuSourcePackage unrolledPackage;
  expect(ocl::coloragent::generateColorProcessorCpuSourcePackage(
      processor,
      snapshot,
      unrolledScheduleContract,
      unrolledPackage
    ).ok(),
    "generated CPU unrolled source package should be produced");
  expect(unrolledPackage.compileTarget.schedulePlan.identity == unrolledSchedulePlan.identity,
    "generated CPU unrolled source package should carry the unrolled schedule plan");
  expect(unrolledPackage.source.find("unroll_count(4)") != std::string::npos,
    "generated CPU unrolled source package should carry the unroll directive");
  expect(unrolledPackage.sourceArtifact.identity != package.sourceArtifact.identity,
    "generated CPU unrolled source package should have a distinct source artifact");

  const ocl::coloragent::ColorProgram powerProgram = makeRuntimePowerProgram();
  ocl::coloragent::ColorProcessor powerProcessor;
  expect(ocl::coloragent::compileScalarColorProcessor(powerProgram, powerProcessor).ok(),
    "generated CPU power fixture should compile");
  const auto powerSnapshot = ocl::coloragent::captureParameterSnapshot(
    powerProgram,
    ocl::coloragent::defaultParameterBlock(powerProgram)
  );
  ocl::coloragent::GeneratedCpuSourcePackage strictPowerPackage;
  expect(ocl::coloragent::generateColorProcessorCpuSourcePackage(
      powerProcessor,
      powerSnapshot,
      unrolledScheduleContract,
      strictPowerPackage
    ).ok(),
    "strict generated CPU power source package should be produced");
  expect(strictPowerPackage.source.find("ocl_phos_cpu_native_pow_lut(") == std::string::npos,
    "strict generated CPU source should not use the approximate power LUT helper");
  auto approximatePowerContract = unrolledScheduleContract;
  approximatePowerContract.mathContractIdentity = "coloragent.cpu.math.approx-pow-lut12-f32.v0";
  approximatePowerContract.sourceAbi = "unit-test-source-abi-approx-pow-lut12";
  ocl::coloragent::GeneratedCpuSchedulePlan approximatePowerSchedulePlan;
  expect(ocl::coloragent::describeGeneratedCpuSchedulePlan(approximatePowerContract, approximatePowerSchedulePlan).ok(),
    "approximate generated CPU power schedule plan should be described");
  expect(approximatePowerSchedulePlan.mathContractIdentity == approximatePowerContract.mathContractIdentity,
    "approximate generated CPU schedule plan should preserve the math contract identity");
  ocl::coloragent::GeneratedCpuSourcePackage approximatePowerPackage;
  expect(ocl::coloragent::generateColorProcessorCpuSourcePackage(
      powerProcessor,
      powerSnapshot,
      approximatePowerContract,
      approximatePowerPackage
    ).ok(),
    "approximate generated CPU power source package should be produced");
  expect(approximatePowerPackage.compileTarget.schedulePlan.identity != strictPowerPackage.compileTarget.schedulePlan.identity,
    "approximate generated CPU math contract should change the schedule identity");
  expect(approximatePowerPackage.sourceArtifact.identity != strictPowerPackage.sourceArtifact.identity,
    "approximate generated CPU math contract should change the source artifact identity");
  expect(approximatePowerPackage.source.find("ocl_phos_cpu_native_prepare_pow_lut") != std::string::npos,
    "approximate generated CPU source should prepare power lookup tables");
  expect(approximatePowerPackage.source.find("static std::once_flag ocl_phos_cpu_native_pow") != std::string::npos,
    "approximate generated CPU source should cache constant power lookup tables");
  expect(approximatePowerPackage.source.find("ocl_phos_cpu_native_pow_lut(ocl_phos_cpu_native_pow") != std::string::npos,
    "approximate generated CPU source should use power lookup tables in pixel operations");

  const auto constantProgram = makeRuntimeAffineProgram(
    ocl::coloragent::ColorProgramParameterBindingKind::constant
  );
  ocl::coloragent::ColorProcessor constantProcessor;
  expect(ocl::coloragent::compileScalarColorProcessor(constantProgram, constantProcessor).ok(),
    "constant generated CPU package fixture should compile");
  const auto constantSnapshot = ocl::coloragent::captureParameterSnapshot(
    constantProgram,
    ocl::coloragent::defaultParameterBlock(constantProgram)
  );
  ocl::coloragent::GeneratedCpuSourcePackage constantPackage;
  expect(ocl::coloragent::generateColorProcessorCpuSourcePackage(
      constantProcessor,
      constantSnapshot,
      contract,
      constantPackage
    ).ok(),
    "constant generated CPU source package should be produced");
  expect(constantPackage.source.find("* 2.0f + 0.100000001f") != std::string::npos,
    "constant generated CPU source should inline constant parameter literals");
  expect(constantPackage.source.find("params.k0") == std::string::npos,
    "constant generated CPU source should not read constant parameters from the params struct");
  ocl::coloragent::ColorProgram changedConstantProgram = constantProgram;
  changedConstantProgram.identity.clear();
  changedConstantProgram.identityInput.clear();
  changedConstantProgram.parameters[0].defaultValue = 7.0;
  expect(ocl::coloragent::finalizeColorProgram(changedConstantProgram).ok(),
    "changed constant fixture program should finalize");
  ocl::coloragent::ColorProcessor changedConstantProcessor;
  expect(ocl::coloragent::compileScalarColorProcessor(changedConstantProgram, changedConstantProcessor).ok(),
    "changed constant fixture should compile");
  const auto changedConstantSnapshot = ocl::coloragent::captureParameterSnapshot(
    changedConstantProgram,
    ocl::coloragent::defaultParameterBlock(changedConstantProgram)
  );
  ocl::coloragent::GeneratedCpuSourcePackage changedConstantPackage;
  expect(ocl::coloragent::generateColorProcessorCpuSourcePackage(
      changedConstantProcessor,
      changedConstantSnapshot,
      contract,
      changedConstantPackage
    ).ok(),
    "changed constant generated CPU source package should be produced");
  expect(changedConstantPackage.compileTarget.identity != constantPackage.compileTarget.identity,
    "constant parameter changes should change generated CPU compile target identity");
  expect(changedConstantPackage.sourceArtifact.identity != constantPackage.sourceArtifact.identity,
    "constant parameter changes should change generated CPU source artifact identity");
}

void colorAgentRuntimeLoadsCborAndExecutesScalarF32() {
  using ocl::resource::MessagePackValue;
  auto mutableField = [](MessagePackValue& value, std::string_view key) -> MessagePackValue& {
    for(auto& field : value.map) {
      if(field.first == key) {
        return field.second;
      }
    }
    throw std::runtime_error("test CBOR map is missing field");
  };

  const ocl::coloragent::ColorProgram program = makeRuntimeAffineProgram();
  std::vector<std::uint8_t> encoded;
  expect(ocl::coloragent::encodeColorProgramCbor(program, encoded).ok(),
    "runtime ColorProgram should encode as deterministic CBOR");

  ocl::coloragent::RuntimeProgram loaded;
  expect(ocl::coloragent::readColorAgentProgramCbor(encoded, loaded).ok(),
    "runtime should read deterministic CBOR ColorProgram");
  expect(ocl::coloragent::runtimeProgramIdentity(loaded) == program.identity,
    "runtime loaded Program should retain semantic ColorProgram identity");
  expect(ocl::coloragent::runtimeProgramPackageIdentity(loaded).rfind("cpp-", 0) == 0,
    "runtime loaded Program should record exact package identity");
  expect(ocl::coloragent::validateColorAgentProgram(loaded).ok(),
    "runtime loaded Program should validate");

  MessagePackValue package = ocl::resource::decodeDeterministicCbor(encoded);
  package.map.push_back({ "unknown", MessagePackValue::makeUnsigned(1) });
  const std::vector<std::uint8_t> unknownField = ocl::resource::encodeDeterministicCbor(package);
  ocl::coloragent::RuntimeProgram rejectedUnknown;
  expect(!ocl::coloragent::readColorAgentProgramCbor(unknownField, rejectedUnknown).ok(),
    "runtime Program reader should reject unknown package fields");

  package = ocl::resource::decodeDeterministicCbor(encoded);
  mutableField(package, "color_program_identity").string = "clp-wrong";
  const std::vector<std::uint8_t> badIdentity = ocl::resource::encodeDeterministicCbor(package);
  ocl::coloragent::RuntimeProgram rejectedIdentity;
  expect(!ocl::coloragent::readColorAgentProgramCbor(badIdentity, rejectedIdentity).ok(),
    "runtime Program reader should reject malformed identity material");

  package = ocl::resource::decodeDeterministicCbor(encoded);
  MessagePackValue& colorProgram = mutableField(package, "color_program");
  MessagePackValue& parameters = mutableField(colorProgram, "parameters");
  expect(parameters.type == ocl::resource::MessagePackValueType::array && !parameters.array.empty(),
    "runtime ColorProgram CBOR should carry parameter records");
  expect(
    mutableField(parameters.array[0], "binding_kind").unsignedInteger ==
      static_cast<std::uint64_t>(ocl::coloragent::ColorProgramParameterBindingKind::runtime),
    "runtime ColorProgram CBOR should carry parameter binding kind"
  );
  MessagePackValue& operations = mutableField(colorProgram, "operations");
  mutableField(operations.array[0], "kind").unsignedInteger = 999;
  const std::vector<std::uint8_t> badOperation = ocl::resource::encodeDeterministicCbor(package);
  ocl::coloragent::RuntimeProgram rejectedOperation;
  expect(!ocl::coloragent::readColorAgentProgramCbor(badOperation, rejectedOperation).ok(),
    "runtime Program reader should reject invalid operations");

  ocl::coloragent::RuntimeExecutable executable;
  const ocl::coloragent::RuntimeDevice device = ocl::coloragent::scalarCpuRuntimeDevice();
  expect(ocl::coloragent::prepareRuntimeExecutable(loaded, device, executable).ok(),
    "runtime should prepare scalar executable");
  expect(ocl::coloragent::runtimeExecutableIdentity(executable).rfind("cpr-", 0) == 0,
    "runtime executable should expose scalar processor identity");

  ocl::coloragent::ParameterBlock block = ocl::coloragent::defaultRuntimeParameterBlock(loaded);
  const auto snapshot = ocl::coloragent::captureRuntimeParameterSnapshot(loaded, block);
  const auto context = ocl::coloragent::emptyRuntimeContextSnapshot();

  std::array<float, 12> sourceSamples{
    0.0f, 0.1f, 0.2f, -10.0f,
    0.3f, 0.4f, 0.5f, -10.0f,
    0.6f, 0.7f, 0.8f, -10.0f
  };
  std::array<float, 12> outputSamples{};
  ocl::coloragent::RuntimeBufferView sourceView;
  sourceView.data = sourceSamples.data();
  sourceView.byteLength = sizeof(sourceSamples);
  sourceView.pixelStride = sizeof(float) * 4;
  sourceView.shape = ocl::coloragent::RuntimeBufferShape::samples;
  sourceView.sampleCount = 3;
  sourceView.channelModel = ocl::coloragent::RuntimeChannelModel::xyz;
  sourceView.domain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  sourceView.colorSpaceIdentity = "d50-linear-xyz";

  ocl::coloragent::RuntimeBufferView outputView = sourceView;
  outputView.data = outputSamples.data();
  outputView.byteLength = sizeof(outputSamples);

  ocl::coloragent::RuntimeExecutionReport report;
  expect(ocl::coloragent::executeRuntimeF32(
    executable,
    snapshot,
    context,
    sourceView,
    outputView,
    report
  ).ok(), "runtime should execute strided f32 sample buffer");
  expect(report.programIdentity == ocl::coloragent::runtimeProgramIdentity(loaded),
    "runtime report should bind semantic Program identity");
  expect(report.executableIdentity == ocl::coloragent::runtimeExecutableIdentity(executable),
    "runtime report should bind Executable identity");
  expect(report.parameterSnapshotIdentity == snapshot.identity,
    "runtime report should bind ParameterSnapshot identity");
  expect(report.contextSnapshotIdentity == context.identity,
    "runtime report should bind ContextSnapshot identity");
  expectClose(outputSamples[0], 0.1, 0.00000002, "runtime sample x should apply affine");
  expectClose(outputSamples[1], 0.5, 0.00000002, "runtime sample y should apply affine");
  expectClose(outputSamples[2], 1.1, 0.00000008, "runtime sample z should apply affine");
  expectClose(outputSamples[4], 0.7, 0.00000008, "runtime sample x1 should apply affine");
  expectClose(outputSamples[5], 1.4, 0.00000008, "runtime sample y1 should apply affine");
  expectClose(outputSamples[6], 2.3, 0.0000001, "runtime sample z1 should apply affine");

  std::vector<std::uint8_t> reportCbor;
  expect(ocl::coloragent::encodeRuntimeExecutionReportCbor(report, reportCbor).ok(),
    "runtime report should encode as deterministic CBOR");
  const MessagePackValue decodedReport = ocl::resource::decodeDeterministicCbor(reportCbor);
  expect(decodedReport.field("schema") != nullptr,
    "runtime report CBOR should decode as structured artifact");
  expect(decodedReport.field("identity")->string == report.identity,
    "runtime report CBOR should carry report identity");

  const std::string executableIdentityBefore = ocl::coloragent::runtimeExecutableIdentity(executable);
  const std::string programIdentityBefore = ocl::coloragent::runtimeProgramIdentity(loaded);
  expect(ocl::coloragent::setRuntimeParameterValue(block, loaded, 0, 3.0).ok(),
    "runtime parameter update should accept typed value");
  const auto reboundSnapshot = ocl::coloragent::captureRuntimeParameterSnapshot(loaded, block);
  expect(reboundSnapshot.identity != snapshot.identity,
    "runtime parameter update should derive a new snapshot identity");
  expect(ocl::coloragent::runtimeExecutableIdentity(executable) == executableIdentityBefore,
    "runtime parameter update should not change Executable identity");
  expect(ocl::coloragent::runtimeProgramIdentity(loaded) == programIdentityBefore,
    "runtime parameter update should not change Program identity");

  std::array<float, 20> sourceImage{
    0.1f, 0.2f, 0.3f, -1.0f, -1.0f,
    0.4f, 0.5f, 0.6f, -1.0f, -1.0f,
    0.7f, 0.8f, 0.9f, -1.0f, -1.0f,
    1.0f, 1.1f, 1.2f, -1.0f, -1.0f
  };
  std::array<float, 20> outputImage{};
  ocl::coloragent::RuntimeBufferView imageSource;
  imageSource.data = sourceImage.data();
  imageSource.byteLength = sizeof(sourceImage);
  imageSource.pixelStride = sizeof(float) * 5;
  imageSource.rowStride = sizeof(float) * 10;
  imageSource.shape = ocl::coloragent::RuntimeBufferShape::image2d;
  imageSource.width = 2;
  imageSource.height = 2;
  imageSource.channelModel = ocl::coloragent::RuntimeChannelModel::xyz;
  imageSource.domain = ocl::coloragent::ColorProgramDomain::d50LinearXyz;
  imageSource.colorSpaceIdentity = "d50-linear-xyz";

  ocl::coloragent::RuntimeBufferView imageOutput = imageSource;
  imageOutput.data = outputImage.data();
  imageOutput.byteLength = sizeof(outputImage);
  ocl::coloragent::RuntimeExecutionReport imageReport;
  expect(ocl::coloragent::executeRuntimeF32(
    executable,
    reboundSnapshot,
    context,
    imageSource,
    imageOutput,
    imageReport
  ).ok(), "runtime should execute strided f32 image buffer");
  expectClose(outputImage[0], 0.4, 0.00000002, "runtime image x should use rebound parameter");
  expectClose(outputImage[1], 0.8, 0.00000008, "runtime image y should use existing parameter");
  expectClose(outputImage[2], 1.5, 0.0000001, "runtime image z should use existing parameter");
  expect(imageReport.width == 2 && imageReport.height == 2 && imageReport.sampleCount == 4,
    "runtime image report should record image shape");
}

void colorSpaceCborRoundTripsOwnerVariants() {
  const ocl::coloragent::ColorSpace named =
    ocl::coloragent::NamedColorSpace{
      ocl::coloragent::NamedProfileId::parse(ocl::coloragent::kSrgbProfile),
      ocl::coloragent::canonicalColorProfileIdForNamedProfile(
        ocl::coloragent::NamedProfileId::parse(ocl::coloragent::kSrgbProfile)
      )
    };
  const auto namedBytes = ocl::coloragent::encodeColorSpaceCbor(named);
  const auto namedDecoded = ocl::coloragent::readColorSpaceCbor(namedBytes);
  const auto* namedValue = std::get_if<ocl::coloragent::NamedColorSpace>(&namedDecoded);
  expect(namedValue != nullptr, "ColorAgent ColorSpace should round-trip named variant");
  expect(namedValue->encoding.str() == ocl::coloragent::kSrgbProfile,
    "ColorAgent ColorSpace should preserve named profile id");
  expect(namedValue->exactIccEvidence &&
      namedValue->exactIccEvidence->str() ==
        ocl::coloragent::canonicalColorProfileIdForNamedProfile(namedValue->encoding)->str(),
    "ColorAgent ColorSpace should preserve named ICC evidence");

  const ocl::coloragent::IccColorSpace icc =
    ocl::coloragent::characterizeIccProfile(ocl::coloragent::srgbProfileIcc());
  const auto iccBytes = ocl::coloragent::encodeColorSpaceCbor(
    ocl::coloragent::ColorSpace{ icc }
  );
  const auto iccDecoded = ocl::coloragent::readColorSpaceCbor(iccBytes);
  const auto* iccValue = std::get_if<ocl::coloragent::IccColorSpace>(&iccDecoded);
  expect(iccValue != nullptr, "ColorAgent ColorSpace should round-trip ICC variant");
  expect(iccValue->profile.identity == icc.profile.identity,
    "ColorAgent ColorSpace should preserve ICC identity");
  expect(iccValue->profile.profileClass == icc.profile.profileClass,
    "ColorAgent ColorSpace should preserve ICC profile class");
  expect(iccValue->profile.dataColourSpace == icc.profile.dataColourSpace,
    "ColorAgent ColorSpace should preserve ICC data colour space");
  expect(iccValue->profile.pcs == icc.profile.pcs,
    "ColorAgent ColorSpace should preserve ICC profile connection space");
  expect(iccValue->profile.profileClassSignature == icc.profile.profileClassSignature,
    "ColorAgent ColorSpace should preserve ICC profile-class signature");
  expect(iccValue->profile.dataColourSpaceSignature == icc.profile.dataColourSpaceSignature,
    "ColorAgent ColorSpace should preserve ICC data colour-space signature");
  expect(iccValue->profile.pcsSignature == icc.profile.pcsSignature,
    "ColorAgent ColorSpace should preserve ICC PCS signature");
  expect(iccValue->profile.versionRaw == icc.profile.versionRaw,
    "ColorAgent ColorSpace should preserve ICC version");
  expect(iccValue->profile.channelCount == icc.profile.channelCount,
    "ColorAgent ColorSpace should preserve ICC channel count");
  expect(iccValue->namedEquivalent == icc.namedEquivalent,
    "ColorAgent ColorSpace should preserve ICC named equivalence");

  const ocl::coloragent::ColorSpace nclx =
    ocl::coloragent::NclxColorSpace{
      ocl::coloragent::NclxColor{ 9, 8, 0, true },
      std::nullopt
    };
  const auto nclxBytes = ocl::coloragent::encodeColorSpaceCbor(nclx);
  const auto nclxDecoded = ocl::coloragent::readColorSpaceCbor(nclxBytes);
  const auto* nclxValue = std::get_if<ocl::coloragent::NclxColorSpace>(&nclxDecoded);
  expect(nclxValue != nullptr, "ColorAgent ColorSpace should round-trip NCLX variant");
  expect(nclxValue->nclx.matrixCoefficients == 0,
    "ColorAgent ColorSpace should preserve valid zero NCLX matrix coefficient");
  expect(nclxValue->nclx == std::get<ocl::coloragent::NclxColorSpace>(nclx).nclx,
    "ColorAgent ColorSpace should preserve NCLX facts");
  expect(!nclxValue->namedEquivalent,
    "ColorAgent ColorSpace should preserve absent NCLX named equivalent");

  auto badIcc = ocl::resource::MessagePackValue::makeMap({
    { "type", ocl::resource::MessagePackValue::makeString("icc") },
    { "profile", ocl::resource::MessagePackValue::makeString("icc-111111111111") },
    { "model", ocl::resource::MessagePackValue::makeString("rgb") },
    { "profile_class", ocl::resource::MessagePackValue::makeString("mntr") },
    { "data_colour_space", ocl::resource::MessagePackValue::makeString("GRAY") },
    { "pcs", ocl::resource::MessagePackValue::makeString("XYZ ") },
    { "version", ocl::resource::MessagePackValue::makeUnsigned(0x04400000) },
    { "channels", ocl::resource::MessagePackValue::makeUnsigned(3) }
  });
  bool rejected = false;
  try {
    (void)ocl::coloragent::readColorSpaceCbor(
      ocl::resource::encodeDeterministicCbor(badIcc)
    );
  } catch (const std::invalid_argument& error) {
    rejected = std::string(error.what()).find("contradicts") != std::string::npos;
  }
  expect(rejected,
    "ColorAgent ColorSpace should reject contradictory ICC facts");
}

ocl::coloragent::ColorProgram resolvedLinearRgbIdentityProgram() {
  ocl::coloragent::ColorProgram program;
  program.label = "colour-execution-plan-identity";
  program.inputDomain = ocl::coloragent::ColorProgramDomain::resolvedLinearRgb;
  program.outputDomain = ocl::coloragent::ColorProgramDomain::resolvedLinearRgb;

  ocl::coloragent::ColorProgramOperation matrix;
  matrix.kind = ocl::coloragent::ColorProgramOperationKind::matrix3x3;
  matrix.label = "identity-matrix";
  matrix.inputDomain = ocl::coloragent::ColorProgramDomain::resolvedLinearRgb;
  matrix.outputDomain = ocl::coloragent::ColorProgramDomain::resolvedLinearRgb;
  matrix.matrix.values = {
    1.0, 0.0, 0.0,
    0.0, 1.0, 0.0,
    0.0, 0.0, 1.0
  };
  program.operations.push_back(matrix);
  expect(ocl::coloragent::finalizeColorProgram(program).ok(),
    "test ColorProgram for colour execution planning should finalize");
  return program;
}

ocl::coloragent::ColourExecutionPlanningRequest colourExecutionPlanningRequest(
  bool supportsBackendManagedLayerContentRealization = false
) {
  ocl::coloragent::ColourExecutionPlanningRequest request;
  request.sourceProfileMaterial = ocl::coloragent::srgbProfileIcc();
  request.sourceColorSpace = ocl::coloragent::ColorSpace{
    ocl::coloragent::characterizeIccProfile(request.sourceProfileMaterial)
  };
  request.layerContentProfileMaterial = rgbMatrixIccWithTrc(gammaTag(2.2), "Unnamed Layer RGB");
  request.layerContentColorSpace = ocl::coloragent::ColorSpace{
    ocl::coloragent::characterizeIccProfile(request.layerContentProfileMaterial)
  };
  request.physicalDisplayProfileMaterial = rgbMatrixIccWithTrc(gammaTag(1.8), "Unnamed Monitor RGB");
  request.physicalDisplayColorSpace = ocl::coloragent::ColorSpace{
    ocl::coloragent::characterizeIccProfile(request.physicalDisplayProfileMaterial)
  };
  request.sourceProvenance = "test.source";
  request.layerContentProvenance = "test.layer.content";
  request.physicalDisplayProvenance = "test.colorsync.display";
  request.coreProgram = resolvedLinearRgbIdentityProgram();
  request.parameterSnapshot = ocl::coloragent::captureParameterSnapshot(
    request.coreProgram,
    ocl::coloragent::defaultParameterBlock(request.coreProgram)
  );
  ocl::coloragent::ColourExecutionDomainBinding execution;
  execution.portIdentity = "resolved-working-rgb";
  execution.domain = ocl::coloragent::ColorProgramDomain::resolvedLinearRgb;
  execution.valueKind = ocl::coloragent::ColorProgramValueKind::colorTriplet;
  execution.colorSpace = ocl::coloragent::ColorSpace{
    ocl::coloragent::characterizeNclx(ocl::coloragent::kRec2020LinearProfileNclx)
  };
  execution.provenance = "test.resolved-domain-policy";
  request.domainBindings.push_back(std::move(execution));
  request.backendCapabilities.backendIdentity = supportsBackendManagedLayerContentRealization
    ? "coloragent.test.backend-managed-terminal"
    : "coloragent.test.fused-callable";
  request.backendCapabilities.supportsBackendManagedLayerContentRealization =
    supportsBackendManagedLayerContentRealization;
  return request;
}

void plansExactUnnamedIccMaterialWithoutNameDependentDestination() {
  const auto request = colourExecutionPlanningRequest();
  const ocl::coloragent::ColourExecutionPlan plan =
    ocl::coloragent::planColourExecution(request);
  expect(plan.ok(), "ColorAgent colour execution plan should accept exact unnamed ICC layer/display facts");
  expect(plan.identity.rfind("cxp-", 0) == 0, "ColorAgent colour execution plan should expose a stable identity");
  expect(plan.source.identity == ocl::coloragent::colorSpaceIdentity(*request.sourceColorSpace),
    "plan should carry exact source ColorSpace identity");
  expect(plan.layerContent.identity ==
      ocl::coloragent::colorSpaceIdentity(*request.layerContentColorSpace),
    "plan should carry exact layer-content ColorSpace identity");
  expect(plan.physicalDisplay.identity ==
      ocl::coloragent::colorSpaceIdentity(*request.physicalDisplayColorSpace),
    "plan should carry exact physical-display ColorSpace identity");
  expect(plan.layerContent.provenance == "test.layer.content",
    "plan should preserve layer-content provenance");
  expect(plan.physicalDisplay.provenance == "test.colorsync.display",
    "plan should preserve physical display provenance for Color Info");
  expect(plan.executionDomain.colorSpaceIdentity ==
      ocl::coloragent::colorSpaceIdentity(*request.domainBindings[0].colorSpace),
    "plan should carry exact execution ColorSpace identity");
  expect(plan.coreProgramIdentity == request.coreProgram.identity,
    "plan should bind the supplied core ColorProgram identity");
  expect(plan.coreCallableArtifactIdentity.rfind("cfa-", 0) == 0,
    "plan should compile a core callable artifact through ColorAgent");
  expect(plan.sourceToExecution.transformProgramIdentity.rfind("tpg-", 0) == 0,
    "plan should produce a source-to-execution TransformProgram");
  expect(plan.source.profileMaterialIdentity == ocl::coloragent::iccIdentityForBytes(request.sourceProfileMaterial),
    "plan should preserve exact source ICC material identity");
  expect(plan.source.profileMaterial == request.sourceProfileMaterial,
    "plan should preserve exact source ICC material bytes");
  expect(plan.layerContent.profileMaterialIdentity ==
      ocl::coloragent::iccIdentityForBytes(request.layerContentProfileMaterial),
    "plan should preserve exact unnamed layer-content ICC material identity");
  expect(plan.layerContent.profileMaterial == request.layerContentProfileMaterial,
    "plan should preserve exact unnamed layer-content ICC material bytes");
  expect(plan.physicalDisplay.profileMaterialIdentity ==
      ocl::coloragent::iccIdentityForBytes(request.physicalDisplayProfileMaterial),
    "plan should preserve exact physical-display ICC material identity");
  expect(plan.physicalDisplay.profileMaterial == request.physicalDisplayProfileMaterial,
    "plan should preserve exact physical-display ICC material bytes");
  expect(plan.terminalCandidates.size() == 1,
    "plan without backend-managed support should return one terminal candidate");
  expect(plan.terminalCandidates[0].realization ==
      ocl::coloragent::ColourExecutionLayerContentRealizationMode::coloragentFusedCallable,
    "default candidate should be a ColorAgent fused callable");
  expect(plan.terminalCandidates[0].transform.transformProgramIdentity.rfind("tpg-", 0) == 0,
    "fused candidate should carry a terminal TransformProgram");
  expect(plan.terminalCandidates[0].identity.rfind("cxc-", 0) == 0,
    "terminal candidate should have a stable identity");
  expect(plan.layerContentProfileMaterialIdentity ==
      ocl::coloragent::iccIdentityForBytes(request.layerContentProfileMaterial),
    "typed layer ICC should materialize supplied unnamed profile material without string admission");
  expect(plan.physicalDisplayProfileMaterialIdentity ==
      ocl::coloragent::iccIdentityForBytes(request.physicalDisplayProfileMaterial),
    "typed physical-display ICC should preserve supplied unnamed profile material");

  const ocl::coloragent::ColourExecutionPlan repeated =
    ocl::coloragent::planColourExecution(request);
  expect(repeated.identity == plan.identity,
    "equivalent colour execution planning request should keep a stable plan identity");

  auto changedLayer = request;
  changedLayer.layerContentProfileMaterial = rgbMatrixIccWithTrc(gammaTag(2.4), "Unnamed Layer RGB Alt");
  changedLayer.layerContentColorSpace = ocl::coloragent::ColorSpace{
    ocl::coloragent::characterizeIccProfile(changedLayer.layerContentProfileMaterial)
  };
  const ocl::coloragent::ColourExecutionPlan changedPlan =
    ocl::coloragent::planColourExecution(changedLayer);
  expect(changedPlan.ok(), "ColorAgent colour execution plan should accept a different typed layer space");
  expect(changedPlan.identity != plan.identity,
    "plan identity should change when the typed layer-content ColorSpace changes");
}

void plansBackendManagedLayerContentRealization() {
  const auto request = colourExecutionPlanningRequest(true);
  const ocl::coloragent::ColourExecutionPlan plan =
    ocl::coloragent::planColourExecution(request);
  expect(plan.ok(), "ColorAgent colour execution plan should accept backend-managed layer-content candidate support");
  expect(plan.terminalCandidates.size() == 2,
    "backend-managed support should add a second semantically valid terminal candidate");
  const auto managed = std::find_if(
    plan.terminalCandidates.begin(),
    plan.terminalCandidates.end(),
    [](const ocl::coloragent::ColourExecutionTerminalCandidate& candidate) {
      return candidate.realization ==
        ocl::coloragent::ColourExecutionLayerContentRealizationMode::backendManagedDestinationRender;
    }
  );
  expect(managed != plan.terminalCandidates.end(),
    "plan should expose a backend-managed destination-render candidate");
  expect(managed->transform.transformProgramIdentity.empty(),
    "backend-managed destination-render candidate should not require a custom ColorAgent terminal TransformProgram");
  expect(managed->transform.callableArtifactIdentity.empty(),
    "backend-managed destination-render candidate should not require a custom terminal callable artifact");
  expect(std::find(
      managed->fusionConstraints.begin(),
      managed->fusionConstraints.end(),
      ocl::coloragent::ColourExecutionFusionConstraint::backendManagedTerminalTransform
    ) != managed->fusionConstraints.end(),
    "backend-managed candidate should expose its fusion constraint");

  const auto fused = std::find_if(
    plan.terminalCandidates.begin(),
    plan.terminalCandidates.end(),
    [](const ocl::coloragent::ColourExecutionTerminalCandidate& candidate) {
      return candidate.realization ==
        ocl::coloragent::ColourExecutionLayerContentRealizationMode::coloragentFusedCallable;
    }
  );
  expect(fused != plan.terminalCandidates.end(),
    "plan should retain the ColorAgent fused callable candidate");
  expect(fused->transform.transformProgramIdentity.rfind("tpg-", 0) == 0,
    "fused candidate should keep a terminal TransformProgram");

  const ocl::coloragent::ColourExecutionPlan noManagedPlan =
    ocl::coloragent::planColourExecution(colourExecutionPlanningRequest());
  expect(noManagedPlan.ok(), "control plan without backend-managed support should compile");
  expect(noManagedPlan.terminalCandidates.size() == 1,
    "control plan should only expose the fused candidate");
  expect(noManagedPlan.identity != plan.identity,
    "terminal candidate set should participate in plan identity");
}

void validatesDestinationCandidateConformanceFixture() {
  auto request = colourExecutionPlanningRequest(true);
  request.layerContentProfileMaterial = ocl::coloragent::srgbProfileIcc();
  request.layerContentColorSpace = ocl::coloragent::ColorSpace{
    ocl::coloragent::characterizeIccProfile(request.layerContentProfileMaterial)
  };
  const ocl::coloragent::ColourExecutionPlan plan =
    ocl::coloragent::planColourExecution(request);
  expect(plan.ok(), "destination candidate conformance plan should compile");
  expect(plan.terminalCandidates.size() == 2,
    "destination candidate conformance plan should expose fused and backend-managed candidates");
  const auto fused = std::find_if(
    plan.terminalCandidates.begin(),
    plan.terminalCandidates.end(),
    [](const ocl::coloragent::ColourExecutionTerminalCandidate& candidate) {
      return candidate.realization ==
        ocl::coloragent::ColourExecutionLayerContentRealizationMode::coloragentFusedCallable;
    }
  );
  const auto managed = std::find_if(
    plan.terminalCandidates.begin(),
    plan.terminalCandidates.end(),
    [](const ocl::coloragent::ColourExecutionTerminalCandidate& candidate) {
      return candidate.realization ==
        ocl::coloragent::ColourExecutionLayerContentRealizationMode::backendManagedDestinationRender;
    }
  );
  expect(fused != plan.terminalCandidates.end(), "conformance plan should expose fused candidate");
  expect(managed != plan.terminalCandidates.end(), "conformance plan should expose backend-managed candidate");
  expect(fused->identity != managed->identity, "realization candidates should keep distinct identities");
  expect(plan.identityInput.find(fused->identity) != std::string::npos &&
      plan.identityInput.find(managed->identity) != std::string::npos,
    "plan identity input should include both terminal candidate identities");

  auto sameBinding = [](const ocl::coloragent::ColorSpaceBinding& left,
      const ocl::coloragent::ColorSpaceBinding& right) {
    return left.identity == right.identity &&
      left.provenance == right.provenance &&
      left.profileMaterialIdentity == right.profileMaterialIdentity &&
      left.profileMaterial == right.profileMaterial;
  };
  expect(sameBinding(fused->input, managed->input),
    "fused and backend-managed candidates should bind the same execution input");
  expect(sameBinding(fused->layerContent, managed->layerContent),
    "fused and backend-managed candidates should bind the same layer-content contract");
  expect(sameBinding(fused->physicalDisplay, managed->physicalDisplay),
    "fused and backend-managed candidates should bind the same physical-display context");
  expect(fused->representationRequirements.outputRepresentation ==
      managed->representationRequirements.outputRepresentation &&
      fused->representationRequirements.sampleStorage == managed->representationRequirements.sampleStorage &&
      fused->representationRequirements.channelLayout == managed->representationRequirements.channelLayout &&
      fused->representationRequirements.transferEncoding == managed->representationRequirements.transferEncoding,
    "fused and backend-managed candidates should bind the same representation requirements");
  expect(std::find(
      fused->fusionConstraints.begin(),
      fused->fusionConstraints.end(),
      ocl::coloragent::ColourExecutionFusionConstraint::noImplicitDomainSubstitution
    ) != fused->fusionConstraints.end(),
    "fused candidate should forbid implicit domain substitution");
  expect(std::find(
      managed->fusionConstraints.begin(),
      managed->fusionConstraints.end(),
      ocl::coloragent::ColourExecutionFusionConstraint::noImplicitDomainSubstitution
    ) != managed->fusionConstraints.end(),
    "backend-managed candidate should forbid implicit domain substitution");
  expect(fused->identityInput.find("rendering_intent=relative-colorimetric") != std::string::npos &&
      managed->identityInput.find("rendering_intent=relative-colorimetric") != std::string::npos,
    "candidate identities should bind rendering intent");
  expect(fused->identityInput.find("black_point_compensation=false") != std::string::npos &&
      managed->identityInput.find("black_point_compensation=false") != std::string::npos,
    "candidate identities should bind black-point compensation");
  expect(fused->transform.transformProgram != nullptr,
    "fused candidate should expose a ColorAgent-owned terminal TransformProgram");
  expect(managed->transform.transformProgram == nullptr &&
      managed->transform.transformProgramIdentity.empty() &&
      managed->transform.callableArtifactIdentity.empty(),
    "backend-managed candidate should not claim ColorAgent-owned terminal execution");

  const std::array<std::uint8_t, 28> sourceBytes{
    0, 0, 0, 255,
    255, 255, 255, 255,
    255, 0, 0, 255,
    0, 255, 0, 255,
    0, 0, 255, 255,
    128, 128, 128, 255,
    51, 128, 204, 255
  };
  std::array<std::uint8_t, 28> outputBytes{};
  ocl::coloragent::BufferView sourceView;
  sourceView.data = const_cast<std::uint8_t*>(sourceBytes.data());
  sourceView.byteLength = sourceBytes.size();
  sourceView.pixelStride = 4;
  sourceView.rowStride = sourceBytes.size();
  sourceView.width = static_cast<std::uint32_t>(sourceBytes.size() / 4);
  sourceView.height = 1;
  sourceView.format.width = sourceView.width;
  sourceView.format.height = 1;
  sourceView.format.bitDepth = 8;
  sourceView.format.sampleStorage = ocl::coloragent::SampleStorage::u8;
  sourceView.format.channelLayout = ocl::coloragent::ChannelLayout::rgba;
  ocl::coloragent::BufferView destinationView = sourceView;
  destinationView.data = outputBytes.data();
  destinationView.byteLength = outputBytes.size();
  const ocl::coloragent::ExecutionResult execution =
    ocl::coloragent::executeTransformProgram(*fused->transform.transformProgram, sourceView, destinationView);
  if (!execution.ok()) {
    throw std::runtime_error(
      "fused destination conformance oracle should execute through ColorAgent: " + execution.reason
    );
  }
  expect(execution.report.transformProgramIdentity == fused->transform.transformProgramIdentity,
    "fused destination oracle should report the terminal TransformProgram identity");

  auto changedPhysical = request;
  changedPhysical.physicalDisplayProfileMaterial = rgbMatrixIccWithTrc(gammaTag(2.4), "Unnamed Monitor RGB Alt");
  changedPhysical.physicalDisplayColorSpace = ocl::coloragent::ColorSpace{
    ocl::coloragent::characterizeIccProfile(changedPhysical.physicalDisplayProfileMaterial)
  };
  const ocl::coloragent::ColourExecutionPlan changedPhysicalPlan =
    ocl::coloragent::planColourExecution(changedPhysical);
  expect(changedPhysicalPlan.ok(), "changed physical display context should still compile");
  expect(changedPhysicalPlan.identity != plan.identity,
    "changing physical-display context should change the plan identity");
  expect(changedPhysicalPlan.terminalCandidates.size() == 2,
    "changed physical-display context should preserve the terminal candidate set");
  const auto changedFused = std::find_if(
    changedPhysicalPlan.terminalCandidates.begin(),
    changedPhysicalPlan.terminalCandidates.end(),
    [](const ocl::coloragent::ColourExecutionTerminalCandidate& candidate) {
      return candidate.realization ==
        ocl::coloragent::ColourExecutionLayerContentRealizationMode::coloragentFusedCallable;
    }
  );
  expect(changedFused != changedPhysicalPlan.terminalCandidates.end(),
    "changed physical-display context should retain fused candidate");
  expect(changedFused->identity != fused->identity,
    "changed physical-display context should change fused candidate identity");
  expect(changedFused->layerContent.profileMaterialIdentity == fused->layerContent.profileMaterialIdentity,
    "changed physical-display context should keep the explicit layer-content contract");
  expect(changedFused->transform.transformProgramIdentity == fused->transform.transformProgramIdentity,
    "normal presentation terminal transform should not bake monitor profile into layer-content bytes");

  const std::filesystem::path profileDir = OCL_COLORAGENT_PROFILE_DIR;
  const std::string fixture =
    readTextFile(profileDir.parent_path() / "fixtures" / "destination-candidate-conformance-v0.json");
  expectFixtureContainsAll(
    fixture,
    {
      "\"schema\": \"coloragent-destination-candidate-conformance@0\"",
      "\"plan_identity\": " + jsonString(plan.identity),
      "\"source_color_space_identity\": " + jsonString(plan.source.identity),
      "\"source_profile_material_identity\": " + jsonString(plan.source.profileMaterialIdentity),
      "\"execution_color_space_identity\": " + jsonString(plan.executionDomain.colorSpaceIdentity),
      "\"execution_profile_material_identity\": " + jsonString(plan.executionDomain.profileMaterialIdentity),
      "\"layer_content_color_space_identity\": " + jsonString(plan.layerContent.identity),
      "\"layer_content_profile_material_identity\": " + jsonString(plan.layerContent.profileMaterialIdentity),
      "\"physical_display_color_space_identity\": " + jsonString(plan.physicalDisplay.identity),
      "\"physical_display_profile_material_identity\": " + jsonString(plan.physicalDisplay.profileMaterialIdentity),
      "\"source_provenance\": \"test.source\"",
      "\"layer_content_provenance\": \"test.layer.content\"",
      "\"physical_display_provenance\": \"test.colorsync.display\"",
      "\"output_representation\": \"rgba8unorm\"",
      "\"channel_layout\": \"rgba\"",
      "\"sample_storage\": \"u8\"",
      "\"transfer_encoding\": \"profile-encoded\"",
      "\"rendering_intent\": \"relative-colorimetric\"",
      "\"black_point_compensation\": false",
      "\"fused_candidate_identity\": " + jsonString(fused->identity),
      "\"backend_managed_candidate_identity\": " + jsonString(managed->identity),
      "\"fused_terminal_transform_program_identity\": " + jsonString(fused->transform.transformProgramIdentity),
      "\"fused_terminal_callable_artifact_identity\": " + jsonString(fused->transform.callableArtifactIdentity),
      "\"backend_managed_terminal_transform_program_identity\": null",
      "\"constraint\": \"no-implicit-domain-substitution\"",
      "\"input_rgba8\": " + byteArrayJson(sourceBytes),
      "\"expected_layer_content_rgba8\": " + byteArrayJson(outputBytes),
      "\"tolerance_lsb\": 1",
      "\"changed_physical_display_plan_identity\": " + jsonString(changedPhysicalPlan.identity),
      "\"changed_physical_display_fused_candidate_identity\": " + jsonString(changedFused->identity),
      "\"changed_physical_display_terminal_transform_program_identity\": " +
        jsonString(changedFused->transform.transformProgramIdentity)
    },
    "destination candidate conformance fixture should match ColorAgent owner facts"
  );
}

void colourExecutionPlanningRejectsMissingDestination() {
  auto request = colourExecutionPlanningRequest();
  request.layerContentColorSpace.reset();
  const ocl::coloragent::ColourExecutionPlan plan =
    ocl::coloragent::planColourExecution(request);
  expect(!plan.ok(), "ColorAgent colour execution planning should reject missing layer content");
  expect(plan.status == ocl::coloragent::ColourExecutionPlanStatus::missingDestinationColorSpace,
    "missing layer content should be a typed failure, not an implicit sRGB fallback");
  expect(plan.identity.empty(), "failed missing-destination plan should not receive a success identity");
}

void colourExecutionPlanningRejectsArbitraryNclxWithoutMaterial() {
  auto request = colourExecutionPlanningRequest();
  request.layerContentProfileMaterial.clear();
  request.layerContentColorSpace = ocl::coloragent::ColorSpace{
    ocl::coloragent::characterizeNclx(ocl::coloragent::NclxColor{ 9, 8, 0, true })
  };
  const ocl::coloragent::ColourExecutionPlan plan =
    ocl::coloragent::planColourExecution(request);
  expect(!plan.ok(), "ColorAgent planning should reject arbitrary NCLX without profile material");
  expect(plan.status == ocl::coloragent::ColourExecutionPlanStatus::unsupportedDestinationColorSpace,
    "arbitrary NCLX without material should be a typed unsupported destination failure");
  expect(plan.reason.find("layer-content") != std::string::npos,
    "arbitrary NCLX rejection should name the unresolved layer-content material");
}

void colourExecutionPlanningRejectsMissingPhysicalDisplayAndUnsupportedRepresentation() {
  auto missingPhysical = colourExecutionPlanningRequest();
  missingPhysical.physicalDisplayColorSpace.reset();
  const ocl::coloragent::ColourExecutionPlan missingPhysicalPlan =
    ocl::coloragent::planColourExecution(missingPhysical);
  expect(!missingPhysicalPlan.ok(),
    "ColorAgent colour execution planning should reject missing physical-display ColorSpace");
  expect(missingPhysicalPlan.status == ocl::coloragent::ColourExecutionPlanStatus::missingDestinationColorSpace,
    "missing physical-display ColorSpace should be a typed destination failure");
  expect(missingPhysicalPlan.identity.empty(),
    "failed missing-physical-display plan should not receive a success identity");

  auto unsupportedRepresentation = colourExecutionPlanningRequest();
  unsupportedRepresentation.outputRepresentation = ocl::coloragent::ColourExecutionOutputRepresentation::rgba16Float;
  const ocl::coloragent::ColourExecutionPlan unsupportedRepresentationPlan =
    ocl::coloragent::planColourExecution(unsupportedRepresentation);
  expect(!unsupportedRepresentationPlan.ok(),
    "ColorAgent colour execution planning should reject unsupported requested output representation");
  expect(unsupportedRepresentationPlan.status ==
      ocl::coloragent::ColourExecutionPlanStatus::unsupportedBackendCapabilities,
    "unsupported requested output representation should be a typed backend-capability failure");
  expect(unsupportedRepresentationPlan.identity.empty(),
    "failed unsupported-representation plan should not receive a success identity");
}

} // namespace

int main(int argc, char** argv) {
  const std::string selected = argc == 3 && std::string_view(argv[1]) == "--case"
    ? argv[2]
    : std::string{};
  std::size_t executed = 0;
  auto run = [&](std::string_view name, auto test) {
    if (!selected.empty() && selected != name) return;
    test();
    executed += 1;
  };
#define RUN_TEST(name) run(#name, name)
  try {
    RUN_TEST(colorProgramBoundaryExcludesAuthoredToolVocabulary);
    RUN_TEST(validatesConformantBytes);
    RUN_TEST(repairsTrailingBytes);
    RUN_TEST(rejectsMalformedBytes);
    RUN_TEST(rejectsInvalidTagExtent);
    RUN_TEST(rejectsInvalidHeaderFacts);
    RUN_TEST(rejectsInvalidTagTableShape);
    RUN_TEST(rejectsFuzzedValidationEdges);
    RUN_TEST(rejectsMissingRequiredTags);
    RUN_TEST(rejectsMissingCopyrightTag);
    RUN_TEST(rejectsInvalidCopyrightTag);
    RUN_TEST(unsupportedProfilesMustPassCommonRequiredTags);
    RUN_TEST(characterizesValidatedIccIndependentlyOfRecognitionAndExecution);
    RUN_TEST(validatesIcc2ProfilesAsUnsupportedProfileModel);
    RUN_TEST(parsesHeaderAndTextTags);
    RUN_TEST(inspectsRgbMatrixAndSharedToneCurves);
    RUN_TEST(verifiesDistributedProfileManifest);
    RUN_TEST(generatedProfilesMatchDistributedPayloads);
    RUN_TEST(rejectsDistributedProfileManifestDrift);
    RUN_TEST(manifestFilenameDoesNotDriveRecognition);
    RUN_TEST(loadsExternalProfileFixtureManifest);
    RUN_TEST(rejectsExternalProfileFixtureManifestDrift);
    RUN_TEST(recognizesNamedProfiles);
    RUN_TEST(recognitionUsesXyTolerance);
    RUN_TEST(recognitionRequiresChromaticAdaptationSemantics);
    RUN_TEST(recognizesLegacyMatrixProfilesWithoutChad);
    RUN_TEST(recognizesNormalRommProfile);
    RUN_TEST(recognizesAcesCgProfile);
    RUN_TEST(recognizesAdobeCmykProfile);
    RUN_TEST(transformsDefaultDecodedSamplesThroughExplicitTarget);
    RUN_TEST(executesTetrahedralLutInterpolation);
    RUN_TEST(directA2BEvaluatorHonorsClutInterpolation);
    RUN_TEST(parsesRgbA2BAsGenericPipeline);
    RUN_TEST(parsesPcsToCmykB2AAsGenericPipeline);
    RUN_TEST(compilesSourceIccMatrixTransform);
    RUN_TEST(lowersMatrixTrcTransformToColorProgramTargetSourcePath);
    RUN_TEST(lowersSampledTrcTransformProgramToSymbolicColorProgramResources);
    RUN_TEST(lowersMatrixTrcIccToMetalCallableColorFragment);
    RUN_TEST(lowersRgbLutIccTransformProgramToColorProgram);
    RUN_TEST(lowersRgbLutIccToMetalCallableColorFragment);
    RUN_TEST(transformProgramReferenceFixtureMatchesRuntime);
    RUN_TEST(executesBoundedCmykDestinationProfile);
    RUN_TEST(writesGeneratedMatrixTrcProfileArtifacts);
    RUN_TEST(evaluatesLegacyA2BLutProfiles);
    RUN_TEST(evaluatesMabA2BStageCombinations);
    RUN_TEST(writesGeneratedSampledProfileArtifacts);
    RUN_TEST(writesGeneratedSampledColorProgramProfileArtifacts);
    RUN_TEST(buildsProfileGamutMeshes);
    RUN_TEST(exposesGeneratedProfileCAbi);
    RUN_TEST(reportsColorAgentCAbiVersions);
    RUN_TEST(exposesPreparedPresentationDestinationCAbi);
    RUN_TEST(exposesOpaqueTransformCAbi);
    RUN_TEST(rejectsUnsupportedTransformContracts);
    RUN_TEST(executesGenericColorProgramPrimitives);
    RUN_TEST(scalarColorProgramUsesF64Parameters);
    RUN_TEST(executesGenericComparisonPredicates);
    RUN_TEST(executesGenericMaskAndSelectionPrimitives);
    RUN_TEST(executesColorProgramScalarProof);
    RUN_TEST(transferTableCurvesMaterializePhysicalResources);
    RUN_TEST(clut3dColorProgramExecutesAndExportsSymbolicResource);
    RUN_TEST(colorProgramParameterBindingKindsDefineValueSemantics);
    RUN_TEST(describesGeneratedCpuCompileTargetAndSourceArtifact);
    RUN_TEST(colorAgentRuntimeLoadsCborAndExecutesScalarF32);
    RUN_TEST(colorSpaceCborRoundTripsOwnerVariants);
    RUN_TEST(plansExactUnnamedIccMaterialWithoutNameDependentDestination);
    RUN_TEST(plansBackendManagedLayerContentRealization);
    RUN_TEST(validatesDestinationCandidateConformanceFixture);
    RUN_TEST(colourExecutionPlanningRejectsMissingDestination);
    RUN_TEST(colourExecutionPlanningRejectsArbitraryNclxWithoutMaterial);
    RUN_TEST(colourExecutionPlanningRejectsMissingPhysicalDisplayAndUnsupportedRepresentation);
    RUN_TEST(readsColourSamplePcsAndProofCmyk);
    RUN_TEST(preparedColourSampleReadoutReusesStableMaterialForManyReads);
    RUN_TEST(convertsD50XyzToLabWithReferenceValues);
    RUN_TEST(colourSampleReadoutRejectsMissingOrUnsupportedProfiles);
  } catch (const std::exception& error) {
    std::cerr << "coloragent case " << (selected.empty() ? "<aggregate>" : selected)
              << " failed: " << error.what() << "\n";
    return EXIT_FAILURE;
  }
  if (!selected.empty() && executed == 0) {
    std::cerr << "unknown ColorAgent test case: " << selected << "\n";
    return EXIT_FAILURE;
  }
#undef RUN_TEST
  return EXIT_SUCCESS;
}
