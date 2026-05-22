#include "EpubProvider.h"

#include <cstring>

namespace snapix {

namespace {
// Shared metadata population used by both the SD- and memory-backed open
// paths. Extracts title/author/cover/page count from the already-loaded
// Epub onto our ContentMetadata struct.
void populateMetadata(ContentMetadata& meta, const std::shared_ptr<Epub>& epub) {
  meta.clear();
  meta.type = ContentType::Epub;

  const std::string& title = epub->getTitle();
  strncpy(meta.title, title.c_str(), sizeof(meta.title) - 1);
  meta.title[sizeof(meta.title) - 1] = '\0';

  const std::string& author = epub->getAuthor();
  strncpy(meta.author, author.c_str(), sizeof(meta.author) - 1);
  meta.author[sizeof(meta.author) - 1] = '\0';

  const std::string& cachePath = epub->getCachePath();
  strncpy(meta.cachePath, cachePath.c_str(), sizeof(meta.cachePath) - 1);
  meta.cachePath[sizeof(meta.cachePath) - 1] = '\0';

  std::string coverPath = epub->getCoverBmpPath();
  strncpy(meta.coverPath, coverPath.c_str(), sizeof(meta.coverPath) - 1);
  meta.coverPath[sizeof(meta.coverPath) - 1] = '\0';

  meta.totalPages = epub->getSpineItemsCount();
  meta.currentPage = 0;
  meta.progressPercent = 0;
}
}  // namespace

Result<void> EpubProvider::open(const char* path, const char* cacheDir) {
  close();

  epub = std::make_shared<Epub>(path, cacheDir);

  if (!epub->load()) {
    epub.reset();
    return ErrVoid(Error::ParseFailed);
  }

  populateMetadata(meta, epub);
  return Ok();
}

Result<void> EpubProvider::openFromMemory(const uint8_t* data, size_t size,
                                          const char* syntheticPath, const char* cacheDir) {
  close();

  if (data == nullptr || size == 0) {
    return ErrVoid(Error::InvalidState);
  }

  epub = std::make_shared<Epub>(data, size, std::string(syntheticPath ? syntheticPath : ""),
                                std::string(cacheDir ? cacheDir : ""));

  if (!epub->load()) {
    epub.reset();
    return ErrVoid(Error::ParseFailed);
  }

  populateMetadata(meta, epub);
  return Ok();
}

void EpubProvider::close() {
  epub.reset();
  meta.clear();
}

uint32_t EpubProvider::pageCount() const { return epub ? epub->getSpineItemsCount() : 0; }

uint16_t EpubProvider::tocCount() const { return epub ? epub->getTocItemsCount() : 0; }

Result<TocEntry> EpubProvider::getTocEntry(uint16_t index) const {
  if (!epub || index >= tocCount()) {
    return Err<TocEntry>(Error::InvalidState);
  }

  auto tocItem = epub->getTocItem(index);
  TocEntry entry;
  strncpy(entry.title, tocItem.title.c_str(), sizeof(entry.title) - 1);
  entry.title[sizeof(entry.title) - 1] = '\0';
  entry.pageIndex = epub->getSpineIndexForTocIndex(index);
  entry.depth = tocItem.level;

  return Ok(entry);
}

}  // namespace snapix
