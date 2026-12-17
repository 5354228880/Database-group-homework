//===----------------------------------------------------------------------===//
//
//                         CMU-DB Project (15-445/645)
//                         ***DO NO SHARE PUBLICLY***
//
// Identification: src/include/index/index_iterator.h
//
// Copyright (c) 2018, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//
/**
 * index_iterator.h
 * For range scan of b+ tree
 */
#pragma once
#include "storage/page/b_plus_tree_leaf_page.h"

namespace bustub {

#define INDEXITERATOR_TYPE IndexIterator<KeyType, ValueType, KeyComparator>

INDEX_TEMPLATE_ARGUMENTS
class IndexIterator {
 public:
  // End sentinel: bpm_=nullptr, page_=nullptr, index_=0.
  IndexIterator();
  // Takes ownership of the pinned page. Precondition: page != nullptr,
  // 0 <= index < leaf->GetSize().
  IndexIterator(BufferPoolManager *bpm, Page *page, int index);
  ~IndexIterator();  // NOLINT

  IndexIterator(const IndexIterator &other);
  auto operator=(const IndexIterator &other) -> IndexIterator &;
  IndexIterator(IndexIterator &&other) noexcept;
  auto operator=(IndexIterator &&other) noexcept -> IndexIterator &;

  auto IsEnd() -> bool;

  auto operator*() -> const MappingType &;

  auto operator++() -> IndexIterator &;

  auto operator==(const IndexIterator &itr) const -> bool { return page_ == itr.page_ && index_ == itr.index_; }

  auto operator!=(const IndexIterator &itr) const -> bool { return !(*this == itr); }

 private:
  using LeafPage = BPlusTreeLeafPage<KeyType, ValueType, KeyComparator>;

  BufferPoolManager *bpm_{nullptr};
  Page *page_{nullptr};  // the iterator owns this pin
  int index_{0};
};

}  // namespace bustub
