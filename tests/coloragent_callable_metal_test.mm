#include "ocl/coloragent/coloragent.hpp"
#include "ocl/coloragent/coloragent_c.h"

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct Float4 {
  float x;
  float y;
  float z;
  float w;
};

void expect(bool condition, std::string_view message) {
  if (!condition) {
    throw std::runtime_error(std::string(message));
  }
}

void expectClose(float actual, double expected, double tolerance, std::string_view message) {
  if (std::fabs(static_cast<double>(actual) - expected) > tolerance) {
    throw std::runtime_error(std::string(message));
  }
}

template <typename Fetch>
std::string cString(Fetch fetch) {
  const std::size_t required = fetch(nullptr, 0);
  if (required == 0) {
    return {};
  }
  std::string value(required + 1, '\0');
  const std::size_t written = fetch(value.data(), value.size());
  expect(written == required, "C string accessor should report a stable length");
  value.resize(required);
  return value;
}

std::vector<std::uint8_t> readFile(const std::string& path) {
  std::ifstream input(path, std::ios::binary);
  expect(input.good(), "profile fixture should be readable");
  return std::vector<std::uint8_t>(
    std::istreambuf_iterator<char>(input),
    std::istreambuf_iterator<char>()
  );
}

void appendU16(std::vector<std::uint8_t>& bytes, std::uint16_t value) {
  bytes.push_back(static_cast<std::uint8_t>((value >> 8) & 0xffu));
  bytes.push_back(static_cast<std::uint8_t>(value & 0xffu));
}

void appendU32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
  bytes.push_back(static_cast<std::uint8_t>((value >> 24) & 0xffu));
  bytes.push_back(static_cast<std::uint8_t>((value >> 16) & 0xffu));
  bytes.push_back(static_cast<std::uint8_t>((value >> 8) & 0xffu));
  bytes.push_back(static_cast<std::uint8_t>(value & 0xffu));
}

void appendI32(std::vector<std::uint8_t>& bytes, std::int32_t value) {
  appendU32(bytes, static_cast<std::uint32_t>(value));
}

void writeU32(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value) {
  bytes.at(offset) = static_cast<std::uint8_t>((value >> 24) & 0xffu);
  bytes.at(offset + 1) = static_cast<std::uint8_t>((value >> 16) & 0xffu);
  bytes.at(offset + 2) = static_cast<std::uint8_t>((value >> 8) & 0xffu);
  bytes.at(offset + 3) = static_cast<std::uint8_t>(value & 0xffu);
}

void writeFourcc(std::vector<std::uint8_t>& bytes, std::size_t offset, std::string_view fourcc) {
  expect(fourcc.size() == 4, "fourcc fixtures must be four bytes");
  for (std::size_t index = 0; index < 4; ++index) {
    bytes.at(offset + index) = static_cast<std::uint8_t>(fourcc[index]);
  }
}

void appendFourcc(std::vector<std::uint8_t>& bytes, std::string_view fourcc) {
  expect(fourcc.size() == 4, "fourcc fixtures must be four bytes");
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

std::vector<std::uint8_t> identityCurve16() {
  std::vector<std::uint8_t> values;
  values.reserve(512);
  for (std::uint32_t index = 0; index < 256; ++index) {
    appendU16(values, static_cast<std::uint16_t>(std::round(static_cast<double>(index) * 65535.0 / 255.0)));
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

ocl::coloragent::ColorFrameFormat rgbU8Format() {
  ocl::coloragent::ColorFrameFormat format;
  format.width = 1;
  format.height = 1;
  format.bitDepth = 8;
  format.sampleStorage = ocl::coloragent::SampleStorage::u8;
  format.bands = { "R", "G", "B" };
  return format;
}

struct CallableFixture {
  explicit CallableFixture(ocl::coloragent::ColorTransformPlan planValue)
    : plan(std::move(planValue)) {}

  ocl::coloragent::ColorTransformPlan plan;
  ocl::coloragent::ColorProcessor processor;
  ocl::coloragent::ParameterSnapshot snapshot;
  ocl::coloragent::CallableColorFragment fragment;
};

CallableFixture makeCallableFixture(ocl::coloragent::SourceProfile sourceProfile) {
  std::vector<std::uint8_t> sourceProfileMaterial;
  if (sourceProfile.iccProfile.empty() &&
      sourceProfile.token == ocl::coloragent::kSrgbProfile) {
    sourceProfileMaterial = readFile(std::string(OCL_COLORAGENT_PROFILE_DIR) + "/srgb.icc");
    sourceProfile.iccProfile = sourceProfileMaterial;
    sourceProfile.token.clear();
  }

  ocl::coloragent::TransformOptions options;
  options.destination.profile = std::string(ocl::coloragent::kSrgbLinearProfile);
  options.destination.transferEncoding = ocl::coloragent::TransferEncoding::linear;

  CallableFixture fixture(
    ocl::coloragent::compileColorTransform(rgbU8Format(), sourceProfile, options)
  );
  expect(fixture.plan.transformProgram != nullptr,
    "callable fixture should compile a TransformProgram: " + fixture.plan.reason);
  ocl::coloragent::ColorProgram lowered;
  expect(ocl::coloragent::lowerTransformProgramToColorProgram(*fixture.plan.transformProgram, lowered).ok(),
    "callable fixture should lower to ColorProgram");
  ocl::coloragent::ExecutionPolicy policy;
  policy.precision = ocl::coloragent::ExecutionPrecision::fast;
  policy.conformance = ocl::coloragent::ExecutionConformance::bounded;
  expect(ocl::coloragent::compileScalarColorProcessor(lowered, fixture.processor, policy).ok(),
    "callable fixture should compile ColorProcessor");
  fixture.snapshot = ocl::coloragent::captureParameterSnapshot(
    lowered,
    ocl::coloragent::defaultParameterBlock(lowered)
  );
  expect(ocl::coloragent::generateCallableColorFragment(
      fixture.processor,
      ocl::coloragent::defaultMetalCallableColorFragmentTargetContract(),
      fixture.fragment
    ).ok(),
    "callable fixture should generate Metal CallableColorFragment");
  return fixture;
}

std::vector<std::uint8_t> resourcePayloadFor(
  const ocl::coloragent::ColorProcessorResourcePayloadSet& payloads,
  const std::string& descriptorIdentity
) {
  const auto found = std::find_if(
    payloads.payloads.begin(),
    payloads.payloads.end(),
    [&](const ocl::coloragent::ColorProcessorResourcePayload& payload) {
      return payload.descriptorIdentity == descriptorIdentity;
    }
  );
  expect(found != payloads.payloads.end(), "fragment resource payload should be materialized");
  return found->bytes;
}

std::string escaped(NSString* value) {
  return value == nil ? std::string() : std::string([value UTF8String]);
}

std::string errorMessage(NSError* error) {
  if (error == nil) {
    return {};
  }
  NSString* description = [error localizedDescription];
  return escaped(description);
}

std::string commandBufferErrorMessage(id<MTLCommandBuffer> commandBuffer) {
  NSError* error = [commandBuffer error];
  return error == nil ? std::string() : errorMessage(error);
}

std::string kernelSourceFor(const ocl::coloragent::CallableColorFragment& fragment) {
  std::string source = fragment.source;
  source += "\n\nkernel void ocl_ca_callable_conformance_kernel(\n";
  source += "    const device float4* input [[buffer(0)]],\n";
  source += "    device float4* output [[buffer(1)]],\n";
  source += "    constant ColorAgentFragmentParameters& parameters [[buffer(2)]],\n";
  source += "    constant ColorAgentFragmentContext& context [[buffer(3)]]";
  for (std::size_t index = 0; index < fragment.resources.size(); ++index) {
    source += ",\n    constant float* ";
    source += fragment.resources[index].localName;
    source += " [[buffer(" + std::to_string(4 + index) + ")]]";
  }
  source += ",\n    uint id [[thread_position_in_grid]]) {\n";
  source += "  const float3 result = ";
  source += fragment.callableSymbol;
  source += "(input[id].xyz, parameters, context";
  for (const auto& resource : fragment.resources) {
    source += ", ";
    source += resource.localName;
  }
  source += ");\n";
  source += "  output[id] = float4(result, 1.0f);\n";
  source += "}\n";
  return source;
}

std::vector<Float4> runMetalCallable(
  const CallableFixture& fixture,
  const std::vector<Float4>& inputs
) {
  @autoreleasepool {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    expect(device != nil, "Darwin Metal callable test requires a system Metal device");
    NSError* error = nil;
    const std::string sourceText = kernelSourceFor(fixture.fragment);
    NSString* source = [NSString stringWithUTF8String:sourceText.c_str()];
    id<MTLLibrary> library = [device newLibraryWithSource:source options:nil error:&error];
    expect(library != nil, "caller-owned Metal library should compile callable fragment: " + errorMessage(error));
    id<MTLFunction> function = [library newFunctionWithName:@"ocl_ca_callable_conformance_kernel"];
    expect(function != nil, "caller-owned Metal kernel should be found");
    id<MTLComputePipelineState> pipeline = [device newComputePipelineStateWithFunction:function error:&error];
    expect(pipeline != nil, "caller-owned Metal pipeline should compile: " + errorMessage(error));

    const std::size_t byteLength = inputs.size() * sizeof(Float4);
    id<MTLBuffer> inputBuffer = [device newBufferWithBytes:inputs.data()
                                                    length:byteLength
                                                   options:MTLResourceStorageModeShared];
    id<MTLBuffer> outputBuffer = [device newBufferWithLength:byteLength
                                                     options:MTLResourceStorageModeShared];
    expect(inputBuffer != nil && outputBuffer != nil, "caller-owned Metal buffers should allocate");

    std::vector<std::uint8_t> parameterBytes(fixture.fragment.parameterBlock.byteLength, 0);
    std::vector<std::uint8_t> contextBytes(fixture.fragment.runtimeContext.byteLength, 0);
    expect(fixture.fragment.parameterBlock.byteLength >= sizeof(std::uint32_t) &&
        fixture.fragment.parameterBlock.alignment == alignof(std::uint32_t),
      "fragment parameter descriptor should construct the fixed block");
    expect(fixture.fragment.runtimeContext.byteLength >= sizeof(std::uint32_t) &&
        fixture.fragment.runtimeContext.alignment == alignof(std::uint32_t),
      "fragment context descriptor should construct the fixed block");
    id<MTLBuffer> parameterBuffer = [device newBufferWithBytes:parameterBytes.data()
                                                        length:parameterBytes.size()
                                                       options:MTLResourceStorageModeShared];
    id<MTLBuffer> contextBuffer = [device newBufferWithBytes:contextBytes.data()
                                                      length:contextBytes.size()
                                                     options:MTLResourceStorageModeShared];
    expect(parameterBuffer != nil && contextBuffer != nil, "callable fixed argument blocks should allocate");

    ocl::coloragent::ColorProcessorResourcePayloadSet payloads;
    expect(ocl::coloragent::materializeColorProcessorResources(
        fixture.processor,
        fixture.snapshot,
        payloads
      ).ok(),
      "callable resources should materialize for caller-owned binding");
    NSMutableArray<id<MTLBuffer>>* resourceBuffers = [NSMutableArray array];
    for (const auto& resource : fixture.fragment.resources) {
      std::vector<std::uint8_t> bytes = resourcePayloadFor(payloads, resource.identity);
      expect(bytes.size() == resource.byteLength, "fragment resource payload should match descriptor byte length");
      id<MTLBuffer> buffer = [device newBufferWithBytes:bytes.data()
                                                 length:bytes.size()
                                                options:MTLResourceStorageModeShared];
      expect(buffer != nil, "callable symbolic resource buffer should allocate");
      [resourceBuffers addObject:buffer];
      [buffer release];
    }

    id<MTLCommandQueue> queue = [device newCommandQueue];
    expect(queue != nil, "caller-owned Metal command queue should allocate");
    id<MTLCommandBuffer> commandBuffer = [queue commandBuffer];
    expect(commandBuffer != nil, "caller-owned Metal command buffer should allocate");
    id<MTLComputeCommandEncoder> encoder = [commandBuffer computeCommandEncoder];
    expect(encoder != nil, "caller-owned Metal encoder should allocate");
    [encoder setComputePipelineState:pipeline];
    [encoder setBuffer:inputBuffer offset:0 atIndex:0];
    [encoder setBuffer:outputBuffer offset:0 atIndex:1];
    [encoder setBuffer:parameterBuffer offset:0 atIndex:2];
    [encoder setBuffer:contextBuffer offset:0 atIndex:3];
    for (NSUInteger index = 0; index < [resourceBuffers count]; ++index) {
      [encoder setBuffer:[resourceBuffers objectAtIndex:index] offset:0 atIndex:4 + index];
    }
    const NSUInteger threadsPerGroup = std::min<NSUInteger>(
      static_cast<NSUInteger>(inputs.size()),
      [pipeline maxTotalThreadsPerThreadgroup]
    );
    [encoder dispatchThreads:MTLSizeMake(inputs.size(), 1, 1)
       threadsPerThreadgroup:MTLSizeMake(threadsPerGroup, 1, 1)];
    [encoder endEncoding];
    [commandBuffer commit];
    [commandBuffer waitUntilCompleted];
    expect([commandBuffer status] == MTLCommandBufferStatusCompleted,
      "caller-owned Metal command buffer should complete: " + commandBufferErrorMessage(commandBuffer));

    std::vector<Float4> output(inputs.size());
    std::memcpy(output.data(), [outputBuffer contents], byteLength);

    [queue release];
    [contextBuffer release];
    [parameterBuffer release];
    [outputBuffer release];
    [inputBuffer release];
    [pipeline release];
    [function release];
    [library release];
    return output;
  }
}

void assertMetalMatchesScalar(const CallableFixture& fixture) {
  const std::vector<Float4> inputs{
    { 0.0f, 0.0f, 0.0f, 1.0f },
    { 0.25f, 0.5f, 0.75f, 1.0f },
    { 0.6f, 0.3f, 0.2f, 1.0f },
    { 1.0f, 0.25f, 0.75f, 1.0f }
  };
  const std::vector<Float4> output = runMetalCallable(fixture, inputs);
  for (std::size_t index = 0; index < inputs.size(); ++index) {
    const std::array<double, 3> reference = ocl::coloragent::transformFloatRgb(
      fixture.plan,
      inputs[index].x,
      inputs[index].y,
      inputs[index].z
    );
    expectClose(output[index].x, reference[0], 0.0005, "Metal callable red should match scalar ColorAgent");
    expectClose(output[index].y, reference[1], 0.0005, "Metal callable green should match scalar ColorAgent");
    expectClose(output[index].z, reference[2], 0.0005, "Metal callable blue should match scalar ColorAgent");
  }
}

struct SampleU8 {
  std::uint8_t red;
  std::uint8_t green;
  std::uint8_t blue;
};

struct PublicCResource {
  ocl_coloragent_callable_fragment_resource_info info{};
  std::string identity;
  std::string localName;
  std::vector<std::uint8_t> payload;
};

struct PublicCCallableFixture {
  ocl_coloragent* agent = nullptr;
  ocl_coloragent_profile* profile = nullptr;
  ocl_coloragent_transform* transform = nullptr;
  ocl_coloragent_callable_fragment* fragment = nullptr;
  ocl_coloragent_callable_fragment_info info{};

  PublicCCallableFixture() = default;
  PublicCCallableFixture(const PublicCCallableFixture&) = delete;
  PublicCCallableFixture& operator=(const PublicCCallableFixture&) = delete;

  PublicCCallableFixture(PublicCCallableFixture&& other) noexcept {
    *this = std::move(other);
  }

  PublicCCallableFixture& operator=(PublicCCallableFixture&& other) noexcept {
    if (this == &other) {
      return *this;
    }
    cleanup();
    agent = other.agent;
    profile = other.profile;
    transform = other.transform;
    fragment = other.fragment;
    info = other.info;
    other.agent = nullptr;
    other.profile = nullptr;
    other.transform = nullptr;
    other.fragment = nullptr;
    other.info = {};
    return *this;
  }

  ~PublicCCallableFixture() {
    cleanup();
  }

  void cleanup() {
    ocl_coloragent_callable_fragment_free(fragment);
    ocl_coloragent_transform_free(transform);
    ocl_coloragent_profile_free(profile);
    ocl_coloragent_free(agent);
    fragment = nullptr;
    transform = nullptr;
    profile = nullptr;
    agent = nullptr;
  }
};

PublicCCallableFixture makePublicCCallableFixture(const std::vector<std::uint8_t>& profileBytes) {
  PublicCCallableFixture fixture;
  expect(ocl_coloragent_new(&fixture.agent) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "public C callable fixture should allocate an agent");
  expect(ocl_coloragent_profile_validate(
      fixture.agent,
      profileBytes.data(),
      profileBytes.size(),
      &fixture.profile
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "public C callable fixture should validate the source profile");

  const char* bands[] = { "R", "G", "B" };
  ocl_coloragent_color_frame_format format{};
  format.width = 1;
  format.height = 1;
  format.bit_depth = 8;
  format.sample_storage = OCL_COLORAGENT_SAMPLE_STORAGE_U8;
  format.bands = bands;
  format.band_count = 3;
  expect(ocl_coloragent_transform_compile_with_options(
      fixture.agent,
      &format,
      fixture.profile,
      ocl_coloragent_transform_compile_options{
        OCL_COLORAGENT_RENDERING_INTENT_RELATIVE_COLORIMETRIC,
        0,
        "srgb@linear",
        OCL_COLORAGENT_TRANSFER_ENCODING_LINEAR,
        OCL_COLORAGENT_CHANNEL_LAYOUT_RGB,
        OCL_COLORAGENT_DESCRIPTOR_SAMPLE_STORAGE_F64
      },
      &fixture.transform
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "public C callable fixture should compile a transform");

  ocl_coloragent_execution_policy policy{};
  expect(ocl_coloragent_transform_default_execution_policy(&policy) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "public C callable fixture should obtain the default execution policy");
  const ocl_coloragent_callable_generation_status status =
    ocl_coloragent_transform_generate_metal_callable_fragment(
      fixture.transform,
      policy,
      &fixture.fragment
    );
  expect(status == OCL_COLORAGENT_CALLABLE_GENERATION_OK,
    ocl_coloragent_callable_generation_status_message(status));
  expect(fixture.fragment != nullptr,
    "public C callable fixture should receive a callable fragment handle");
  expect(ocl_coloragent_callable_fragment_describe(fixture.fragment, &fixture.info) ==
      OCL_COLORAGENT_ICC_PROFILE_OK,
    "public C callable fixture should describe the callable fragment");
  return fixture;
}

std::vector<PublicCResource> publicCResources(const PublicCCallableFixture& fixture) {
  std::vector<PublicCResource> resources;
  resources.reserve(fixture.info.resource_count);
  for (std::size_t index = 0; index < fixture.info.resource_count; ++index) {
    PublicCResource resource;
    expect(ocl_coloragent_callable_fragment_resource_info_at(
        fixture.fragment,
        index,
        &resource.info
      ) == OCL_COLORAGENT_ICC_PROFILE_OK,
      "public C callable resource descriptor should be available");
    resource.identity = cString([&](char* output, std::size_t outputLen) {
      return ocl_coloragent_callable_fragment_resource_identity_at(
        fixture.fragment,
        index,
        output,
        outputLen
      );
    });
    resource.localName = cString([&](char* output, std::size_t outputLen) {
      return ocl_coloragent_callable_fragment_resource_local_name_at(
        fixture.fragment,
        index,
        output,
        outputLen
      );
    });
    const std::size_t payloadBytes =
      ocl_coloragent_callable_fragment_resource_payload_at(fixture.fragment, index, nullptr, 0);
    expect(payloadBytes == resource.info.byte_length,
      "public C callable resource payload length should match the descriptor");
    resource.payload.resize(payloadBytes);
    expect(ocl_coloragent_callable_fragment_resource_payload_at(
        fixture.fragment,
        index,
        resource.payload.data(),
        resource.payload.size()
      ) == payloadBytes,
      "public C callable resource payload should be copyable through the public ABI");
    resources.push_back(std::move(resource));
  }
  return resources;
}

std::string kernelSourceForPublicC(
  const std::string& fragmentSource,
  const std::string& callableSymbol,
  const std::vector<PublicCResource>& resources
) {
  std::string source = fragmentSource;
  source += "\n\nkernel void ocl_ca_callable_conformance_kernel(\n";
  source += "    const device float4* input [[buffer(0)]],\n";
  source += "    device float4* output [[buffer(1)]],\n";
  source += "    constant ColorAgentFragmentParameters& parameters [[buffer(2)]],\n";
  source += "    constant ColorAgentFragmentContext& context [[buffer(3)]]";
  for (std::size_t index = 0; index < resources.size(); ++index) {
    source += ",\n    constant float* ";
    source += resources[index].localName;
    source += " [[buffer(" + std::to_string(4 + index) + ")]]";
  }
  source += ",\n    uint id [[thread_position_in_grid]]) {\n";
  source += "  const float3 result = ";
  source += callableSymbol;
  source += "(input[id].xyz, parameters, context";
  for (const auto& resource : resources) {
    source += ", ";
    source += resource.localName;
  }
  source += ");\n";
  source += "  output[id] = float4(result, 1.0f);\n";
  source += "}\n";
  return source;
}

std::vector<Float4> runPublicCMetalCallable(
  const PublicCCallableFixture& fixture,
  const std::vector<Float4>& inputs
) {
  const std::string callableSymbol = cString([&](char* output, std::size_t outputLen) {
    return ocl_coloragent_callable_fragment_callable_symbol(fixture.fragment, output, outputLen);
  });
  const std::string fragmentSource = cString([&](char* output, std::size_t outputLen) {
    return ocl_coloragent_callable_fragment_source(fixture.fragment, output, outputLen);
  });
  expect(callableSymbol.rfind("ocl_ca_fragment_", 0) == 0,
    "public C callable symbol should be discoverable");
  expect(fragmentSource.find("[[buffer(") == std::string::npos &&
      fragmentSource.find("threadgroup") == std::string::npos &&
      fragmentSource.find("kernel ") == std::string::npos,
    "public C callable source should not assign final bindings, threadgroups or dispatch");
  expect(fixture.info.parameter_byte_length >= sizeof(std::uint32_t) &&
      fixture.info.parameter_alignment == alignof(std::uint32_t) &&
      fixture.info.runtime_context_byte_length >= sizeof(std::uint32_t) &&
      fixture.info.runtime_context_alignment == alignof(std::uint32_t),
    "public C callable descriptor should construct fixed argument blocks");

  const std::vector<PublicCResource> resources = publicCResources(fixture);
  for (std::size_t index = 0; index < resources.size(); ++index) {
    expect(resources[index].localName == "resource" + std::to_string(index),
      "public C callable resources should use descriptor-order local names");
  }
  const std::string kernelSource = kernelSourceForPublicC(fragmentSource, callableSymbol, resources);

  @autoreleasepool {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    expect(device != nil, "public C Metal callable test requires a system Metal device");
    NSError* error = nil;
    NSString* source = [NSString stringWithUTF8String:kernelSource.c_str()];
    id<MTLLibrary> library = [device newLibraryWithSource:source options:nil error:&error];
    expect(library != nil, "public C caller-owned Metal library should compile callable fragment: " + errorMessage(error));
    id<MTLFunction> function = [library newFunctionWithName:@"ocl_ca_callable_conformance_kernel"];
    expect(function != nil, "public C caller-owned Metal kernel should be found");
    id<MTLComputePipelineState> pipeline = [device newComputePipelineStateWithFunction:function error:&error];
    expect(pipeline != nil, "public C caller-owned Metal pipeline should compile: " + errorMessage(error));

    const std::size_t byteLength = inputs.size() * sizeof(Float4);
    id<MTLBuffer> inputBuffer = [device newBufferWithBytes:inputs.data()
                                                    length:byteLength
                                                   options:MTLResourceStorageModeShared];
    id<MTLBuffer> outputBuffer = [device newBufferWithLength:byteLength
                                                     options:MTLResourceStorageModeShared];
    expect(inputBuffer != nil && outputBuffer != nil,
      "public C caller-owned Metal IO buffers should allocate");

    std::vector<std::uint8_t> parameterBytes(fixture.info.parameter_byte_length, 0);
    std::vector<std::uint8_t> contextBytes(fixture.info.runtime_context_byte_length, 0);
    id<MTLBuffer> parameterBuffer = [device newBufferWithBytes:parameterBytes.data()
                                                        length:parameterBytes.size()
                                                       options:MTLResourceStorageModeShared];
    id<MTLBuffer> contextBuffer = [device newBufferWithBytes:contextBytes.data()
                                                      length:contextBytes.size()
                                                     options:MTLResourceStorageModeShared];
    expect(parameterBuffer != nil && contextBuffer != nil,
      "public C callable argument blocks should allocate from descriptor sizes");

    NSMutableArray<id<MTLBuffer>>* resourceBuffers = [NSMutableArray array];
    for (const PublicCResource& resource : resources) {
      id<MTLBuffer> buffer = [device newBufferWithBytes:resource.payload.data()
                                                 length:resource.payload.size()
                                                options:MTLResourceStorageModeShared];
      expect(buffer != nil, "public C callable symbolic resource should allocate");
      [resourceBuffers addObject:buffer];
      [buffer release];
    }

    id<MTLCommandQueue> queue = [device newCommandQueue];
    expect(queue != nil, "public C caller-owned Metal command queue should allocate");
    id<MTLCommandBuffer> commandBuffer = [queue commandBuffer];
    expect(commandBuffer != nil, "public C caller-owned Metal command buffer should allocate");
    id<MTLComputeCommandEncoder> encoder = [commandBuffer computeCommandEncoder];
    expect(encoder != nil, "public C caller-owned Metal encoder should allocate");
    [encoder setComputePipelineState:pipeline];
    [encoder setBuffer:inputBuffer offset:0 atIndex:0];
    [encoder setBuffer:outputBuffer offset:0 atIndex:1];
    [encoder setBuffer:parameterBuffer offset:0 atIndex:2];
    [encoder setBuffer:contextBuffer offset:0 atIndex:3];
    for (NSUInteger index = 0; index < [resourceBuffers count]; ++index) {
      [encoder setBuffer:[resourceBuffers objectAtIndex:index] offset:0 atIndex:4 + index];
    }
    const NSUInteger threadsPerGroup = std::min<NSUInteger>(
      static_cast<NSUInteger>(inputs.size()),
      [pipeline maxTotalThreadsPerThreadgroup]
    );
    [encoder dispatchThreads:MTLSizeMake(inputs.size(), 1, 1)
       threadsPerThreadgroup:MTLSizeMake(threadsPerGroup, 1, 1)];
    [encoder endEncoding];
    [commandBuffer commit];
    [commandBuffer waitUntilCompleted];
    expect([commandBuffer status] == MTLCommandBufferStatusCompleted,
      "public C caller-owned Metal command buffer should complete: " + commandBufferErrorMessage(commandBuffer));

    std::vector<Float4> output(inputs.size());
    std::memcpy(output.data(), [outputBuffer contents], byteLength);

    [queue release];
    [contextBuffer release];
    [parameterBuffer release];
    [outputBuffer release];
    [inputBuffer release];
    [pipeline release];
    [function release];
    [library release];
    return output;
  }
}

void assertPublicCMetalMatchesScalar(const PublicCCallableFixture& fixture) {
  const std::vector<SampleU8> samples{
    { 0, 0, 0 },
    { 64, 128, 192 },
    { 153, 77, 51 },
    { 255, 64, 192 }
  };
  std::vector<Float4> inputs;
  inputs.reserve(samples.size());
  std::vector<std::uint8_t> sourceBytes;
  sourceBytes.reserve(samples.size() * 3);
  for (const SampleU8 sample : samples) {
    inputs.push_back({
      static_cast<float>(sample.red) / 255.0f,
      static_cast<float>(sample.green) / 255.0f,
      static_cast<float>(sample.blue) / 255.0f,
      1.0f
    });
    sourceBytes.push_back(sample.red);
    sourceBytes.push_back(sample.green);
    sourceBytes.push_back(sample.blue);
  }

  std::vector<double> reference(samples.size() * 3, 0.0);
  expect(ocl_coloragent_transform_rgb_u8_buffer(
      fixture.transform,
      ocl_coloragent_u8_buffer_view{
        sourceBytes.data(),
        sourceBytes.size(),
        3,
        static_cast<std::uint32_t>(samples.size())
      },
      ocl_coloragent_rgb_f64_buffer_view{
        reference.data(),
        reference.size(),
        3,
        static_cast<std::uint32_t>(samples.size())
      }
    ) == OCL_COLORAGENT_ICC_PROFILE_OK,
    "public C scalar reference should execute");

  const std::vector<Float4> output = runPublicCMetalCallable(fixture, inputs);
  for (std::size_t index = 0; index < samples.size(); ++index) {
    expectClose(output[index].x, reference[index * 3], 0.0005,
      "public C Metal callable red should match scalar ColorAgent");
    expectClose(output[index].y, reference[index * 3 + 1], 0.0005,
      "public C Metal callable green should match scalar ColorAgent");
    expectClose(output[index].z, reference[index * 3 + 2], 0.0005,
      "public C Metal callable blue should match scalar ColorAgent");
  }
}

void matrixTrcCallableExecutesInCallerOwnedMetalKernel() {
  ocl::coloragent::SourceProfile sourceProfile;
  sourceProfile.token = std::string(ocl::coloragent::kSrgbProfile);
  CallableFixture fixture = makeCallableFixture(std::move(sourceProfile));
  expect(fixture.fragment.resources.empty(), "matrix/TRC callable should not need symbolic resources");
  assertMetalMatchesScalar(fixture);
}

void rgbLutCallableExecutesInCallerOwnedMetalKernel() {
  ocl::coloragent::SourceProfile sourceProfile;
  sourceProfile.iccProfile = rgbA2BIcc(identityMft2A2BTag());
  CallableFixture fixture = makeCallableFixture(std::move(sourceProfile));
  expect(!fixture.fragment.resources.empty(), "RGB LUT callable should expose a symbolic CLUT resource");
  assertMetalMatchesScalar(fixture);
}

void matrixTrcCallableExecutesThroughPublicCAbi() {
  const std::vector<std::uint8_t> profileBytes =
    readFile(std::string(OCL_COLORAGENT_PROFILE_DIR) + "/adobe-rgb.icc");
  PublicCCallableFixture fixture = makePublicCCallableFixture(profileBytes);
  expect(fixture.info.resource_count == 0,
    "public C matrix/TRC callable should not require symbolic resources");
  assertPublicCMetalMatchesScalar(fixture);
}

void rgbLutCallableExecutesThroughPublicCAbi() {
  PublicCCallableFixture fixture = makePublicCCallableFixture(rgbA2BIcc(identityMft2A2BTag()));
  expect(fixture.info.resource_count >= 1,
    "public C RGB LUT callable should expose symbolic resources");
  assertPublicCMetalMatchesScalar(fixture);
}

} // namespace

int main() {
  try {
    matrixTrcCallableExecutesInCallerOwnedMetalKernel();
    rgbLutCallableExecutesInCallerOwnedMetalKernel();
    matrixTrcCallableExecutesThroughPublicCAbi();
    rgbLutCallableExecutesThroughPublicCAbi();
  } catch (const std::exception& error) {
    NSLog(@"ColorAgent callable Metal conformance failed: %s", error.what());
    return 1;
  }
  return 0;
}
