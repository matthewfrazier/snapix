#pragma once

#include <FS.h>
#include <LittleFS.h>
#include <SDCardManager.h>  // For FsFile (used by other parsers transitively including this).

#include <string>
#include <unordered_map>
#include <vector>

class BookMetadataCache {
 public:
  struct BookMetadata {
    std::string title;
    std::string author;
    std::string language;
    std::string coverItemHref;
    std::string textReferenceHref;
  };

  struct SpineEntry {
    std::string href;
    int16_t tocIndex;

    SpineEntry() : tocIndex(-1) {}
    SpineEntry(std::string href, const int16_t tocIndex) : href(std::move(href)), tocIndex(tocIndex) {}
  };

  struct TocEntry {
    std::string title;
    std::string href;
    std::string anchor;
    uint8_t level;
    int16_t spineIndex;

    TocEntry() : level(0), spineIndex(-1) {}
    TocEntry(std::string title, std::string href, std::string anchor, const uint8_t level, const int16_t spineIndex)
        : title(std::move(title)),
          href(std::move(href)),
          anchor(std::move(anchor)),
          level(level),
          spineIndex(spineIndex) {}
  };

 private:
  std::string cachePath;
  uint32_t lutOffset;
  uint16_t spineCount;
  uint16_t tocCount;
  bool loaded;
  bool buildMode;

  // Cache lives on LittleFS (internal flash) per config.h — required for the
  // embedded-books read path (no SD), and was always the intent of v2.0.60.
  fs::File bookFile;
  // Temp file handles during build
  fs::File spineFile;
  fs::File tocFile;

  // Cached spine hrefs for O(1) lookup during TOC pass
  std::unordered_map<std::string, int> spineHrefIndex;

  uint32_t writeSpineEntry(fs::File& file, const SpineEntry& entry) const;
  uint32_t writeTocEntry(fs::File& file, const TocEntry& entry) const;
  SpineEntry readSpineEntry(fs::File& file) const;
  TocEntry readTocEntry(fs::File& file) const;

 public:
  BookMetadata coreMetadata;

  explicit BookMetadataCache(std::string cachePath)
      : cachePath(std::move(cachePath)), lutOffset(0), spineCount(0), tocCount(0), loaded(false), buildMode(false) {}
  ~BookMetadataCache() = default;

  // Building phase (stream to disk immediately)
  bool beginWrite();
  bool beginContentOpfPass();
  void createSpineEntry(const std::string& href);
  bool endContentOpfPass();
  bool beginTocPass();
  void createTocEntry(const std::string& title, const std::string& href, const std::string& anchor, uint8_t level);
  bool endTocPass();
  bool endWrite();
  bool cleanupTmpFiles() const;

  // Post-processing to update mappings and sizes
  bool buildBookBin(const std::string& epubPath, const BookMetadata& metadata);

  // Reading phase (read mode)
  bool load();
  SpineEntry getSpineEntry(int index);
  TocEntry getTocEntry(int index);
  int getSpineCount() const { return spineCount; }
  int getTocCount() const { return tocCount; }
  bool isLoaded() const { return loaded; }
};
