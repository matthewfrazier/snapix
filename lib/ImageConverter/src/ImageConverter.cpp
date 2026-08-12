#include "ImageConverter.h"

#include <FsHelpers.h>
#include <JpegToBmpConverter.h>
#include <Logging.h>
#include <SharedSpiLock.h>

#define TAG "IMG_CONV"
#include <G4ToBmpConverter.h>
#include <Jbig2ToBmpConverter.h>
#include <PngToBmpConverter.h>
#include <SDCardManager.h>

namespace {

class JpegImageConverter : public ImageConverter {
 public:
  bool convert(snapix::fsx::IFsFile& input, Print& output, const ImageConvertConfig& config) override {
    // Quick mode: simple threshold instead of dithering
    if (config.quickMode) {
      return JpegToBmpConverter::jpegFileToBmpStreamQuick(input, output, config.maxWidth, config.maxHeight,
                                                          config.shouldAbort);
    }
    if (config.maxWidth == 450 && config.maxHeight == 750 && !config.shouldAbort) {
      return config.oneBit ? JpegToBmpConverter::jpegFileTo1BitBmpStream(input, output)
                           : JpegToBmpConverter::jpegFileToBmpStream(input, output);
    }
    return config.oneBit
               ? JpegToBmpConverter::jpegFileTo1BitBmpStreamWithSize(input, output, config.maxWidth, config.maxHeight)
               : JpegToBmpConverter::jpegFileToBmpStreamWithSize(input, output, config.maxWidth, config.maxHeight,
                                                                 config.shouldAbort);
  }

  const char* formatName() const override { return "JPEG"; }
};

class PngImageConverter : public ImageConverter {
 public:
  bool convert(snapix::fsx::IFsFile& input, Print& output, const ImageConvertConfig& config) override {
    // Quick mode: simple threshold instead of dithering
    if (config.quickMode) {
      return PngToBmpConverter::pngFileToBmpStreamQuick(input, output, config.maxWidth, config.maxHeight,
                                                        config.shouldAbort);
    }
    // Note: PNG converter always produces 2-bit output. Unlike JPEG, PNG does not support
    // 1-bit dithering (oneBit flag is ignored). PNG thumbnails will be slightly larger but
    // render at the same speed since the display hardware handles both formats equally.
    return PngToBmpConverter::pngFileToBmpStreamWithSize(input, output, config.maxWidth, config.maxHeight,
                                                         config.shouldAbort);
  }

  const char* formatName() const override { return "PNG"; }
};

class BmpImageConverter : public ImageConverter {
 public:
  bool convert(snapix::fsx::IFsFile& input, Print& output, const ImageConvertConfig& config) override {
    (void)config;
    uint8_t buffer[512];
    while (input.available()) {
      const int readResult = input.read(buffer, sizeof(buffer));
      if (readResult <= 0) {
        return false;
      }
      const size_t bytesRead = static_cast<size_t>(readResult);
      if (output.write(buffer, bytesRead) != bytesRead) {
        return false;
      }
    }
    return true;
  }

  const char* formatName() const override { return "BMP"; }
};

class Jbig2ImageConverter : public ImageConverter {
 public:
  bool convert(snapix::fsx::IFsFile& input, Print& output, const ImageConvertConfig& config) override {
    // JBIG2 output is already 1-bit; downsize/quick-mode flags are ignored —
    // the encoder decided the resolution at bake time. maxWidth/maxHeight
    // are treated as hints only; the decoder streams whatever size the file
    // has and the reader downstream lays it out to fit.
    (void)config;
    return Jbig2ToBmpConverter::jbig2FileToBmpStream(input, output, config.shouldAbort);
  }

  const char* formatName() const override { return "JBIG2"; }
};

class G4ImageConverter : public ImageConverter {
 public:
  bool convert(snapix::fsx::IFsFile& input, Print& output, const ImageConvertConfig& config) override {
    // Same as JBIG2: baked at fixed resolution, ignore size hints, stream 1-bit.
    (void)config;
    return G4ToBmpConverter::g4FileToBmpStream(input, output, config.shouldAbort);
  }

  const char* formatName() const override { return "G4"; }
};

JpegImageConverter jpegConverter;
PngImageConverter pngConverter;
BmpImageConverter bmpConverter;
Jbig2ImageConverter jbig2Converter;
G4ImageConverter g4Converter;

}  // namespace

ImageConverter* ImageConverterFactory::getConverter(const std::string& filePath) {
  if (FsHelpers::isJpegFile(filePath)) {
    return &jpegConverter;
  }
  if (FsHelpers::isPngFile(filePath)) {
    return &pngConverter;
  }
  if (FsHelpers::isBmpFile(filePath)) {
    return &bmpConverter;
  }
  if (FsHelpers::isJbig2File(filePath)) {
    return &jbig2Converter;
  }
  if (FsHelpers::isG4File(filePath)) {
    return &g4Converter;
  }
  return nullptr;
}

bool ImageConverterFactory::convertToBmp(const std::string& inputPath, const std::string& outputPath,
                                         const ImageConvertConfig& config) {
  snapix::spi::SharedBusLock busLock;
  if (!busLock) {
    LOG_ERR(config.logTag, "Shared SPI lock unavailable for image conversion");
    return false;
  }

  ImageConverter* converter = getConverter(inputPath);
  if (!converter) {
    LOG_ERR(config.logTag, "Unsupported image format: %s", inputPath.c_str());
    return false;
  }

  auto inputFile = FsMan.openForRead(config.logTag, inputPath);
  if (!inputFile) {
    LOG_ERR(config.logTag, "Failed to open input file: %s", inputPath.c_str());
    return false;
  }

  auto outputFile = FsMan.openForWrite(config.logTag, outputPath);
  if (!outputFile) {
    LOG_ERR(config.logTag, "Failed to create output file: %s", outputPath.c_str());
    return false;
  }

  const bool success = converter->convert(*inputFile, outputFile->asPrint(), config);

  inputFile->close();
  outputFile->close();

  if (success) {
    LOG_INF(config.logTag, "Converted %s to BMP: %s", converter->formatName(), outputPath.c_str());
  } else {
    LOG_ERR(config.logTag, "Failed to convert %s to BMP", converter->formatName());
    FsMan.remove(outputPath.c_str());
  }

  return success;
}

bool ImageConverterFactory::isSupported(const std::string& filePath) { return FsHelpers::isImageFile(filePath); }
