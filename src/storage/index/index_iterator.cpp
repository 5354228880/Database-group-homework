/**
 * index_iterator.cpp
 */
#include <cassert>

#include "storage/index/index_iterator.h"

namespace bustub {

/*
 * NOTE: you can change the destructor/constructor method here
 * set your own input parameters
 */
INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::IndexIterator() = default;

INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::IndexIterator(BufferPoolManager *bpm, Page *page, int index)
    : bpm_(bpm), page_(page), index_(index) {
  assert(bpm_ != nullptr);
  assert(page_ != nullptr);
  assert(index_ >= 0 && index_ < reinterpret_cast<const LeafPage *>(page_->GetData())->GetSize());
}

INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::~IndexIterator() {
  if (page_ != nullptr) {
    assert(bpm_ != nullptr);
    bpm_->UnpinPage(page_->GetPageId(), false);
  }
}

INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::IndexIterator(const IndexIterator &other) : bpm_(other.bpm_), index_(other.index_) {
  if (other.page_ != nullptr) {
    assert(bpm_ != nullptr);
    page_ = bpm_->FetchPage(other.page_->GetPageId());
    if (page_ == nullptr) {
      bpm_ = nullptr;
      index_ = 0;
    }
  }
}

INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator=(const IndexIterator &other) -> INDEXITERATOR_TYPE & {
  if (this != &other) {
    if (page_ != nullptr) {
      assert(bpm_ != nullptr);
      bpm_->UnpinPage(page_->GetPageId(), false);
      page_ = nullptr;
    }
    bpm_ = other.bpm_;
    index_ = other.index_;
    if (other.page_ != nullptr) {
      assert(bpm_ != nullptr);
      page_ = bpm_->FetchPage(other.page_->GetPageId());
      if (page_ == nullptr) {
        bpm_ = nullptr;
        index_ = 0;
      }
    }
  }
  return *this;
}

INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::IndexIterator(IndexIterator &&other) noexcept
    : bpm_(other.bpm_), page_(other.page_), index_(other.index_) {
  other.bpm_ = nullptr;
  other.page_ = nullptr;
  other.index_ = 0;
}

INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator=(IndexIterator &&other) noexcept -> INDEXITERATOR_TYPE & {
  if (this != &other) {
    if (page_ != nullptr) {
      assert(bpm_ != nullptr);
      bpm_->UnpinPage(page_->GetPageId(), false);
    }
    bpm_ = other.bpm_;
    page_ = other.page_;
    index_ = other.index_;
    other.bpm_ = nullptr;
    other.page_ = nullptr;
    other.index_ = 0;
  }
  return *this;
}

INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::IsEnd() -> bool { return page_ == nullptr; }

INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator*() -> const MappingType & {
  assert(!IsEnd());
  auto *leaf = reinterpret_cast<const LeafPage *>(page_->GetData());
  assert(index_ >= 0 && index_ < leaf->GetSize());
  return leaf->GetItem(index_);
}

INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator++() -> INDEXITERATOR_TYPE & {
  if (IsEnd()) {
    return *this;
  }
  auto *leaf = reinterpret_cast<const LeafPage *>(page_->GetData());
  if (index_ + 1 < leaf->GetSize()) {
    ++index_;
    return *this;
  }
  page_id_t next_page_id = leaf->GetNextPageId();
  bpm_->UnpinPage(page_->GetPageId(), false);
  if (next_page_id == INVALID_PAGE_ID) {
    bpm_ = nullptr;
    page_ = nullptr;
    index_ = 0;
    return *this;
  }
  page_ = bpm_->FetchPage(next_page_id);
  index_ = 0;
  if (page_ == nullptr) {
    bpm_ = nullptr;
  }
  return *this;
}

template class IndexIterator<GenericKey<4>, RID, GenericComparator<4>>;

template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>>;

template class IndexIterator<GenericKey<16>, RID, GenericComparator<16>>;

template class IndexIterator<GenericKey<32>, RID, GenericComparator<32>>;

template class IndexIterator<GenericKey<64>, RID, GenericComparator<64>>;

}  // namespace bustub
