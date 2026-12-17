//===----------------------------------------------------------------------===//
//
//                         CMU-DB Project (15-445/645)
//                         ***DO NO SHARE PUBLICLY***
//
// Identification: src/page/b_plus_tree_leaf_page.cpp
//
// Copyright (c) 2018, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include <sstream>

#include "common/exception.h"
#include "common/rid.h"
#include "storage/page/b_plus_tree_leaf_page.h"

namespace bustub {

/*****************************************************************************
 * HELPER METHODS AND UTILITIES
 *****************************************************************************/

/**
 * Init method after creating a new leaf page
 * Including set page type, set current size to zero, set page id/parent id, set
 * next page id and set max size
 */
INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::Init(page_id_t page_id, page_id_t parent_id, int max_size) {
  SetPageType(IndexPageType::LEAF_PAGE);
  SetSize(0);
  SetMaxSize(max_size);
  SetParentPageId(parent_id);
  SetPageId(page_id);
  SetNextPageId(INVALID_PAGE_ID);
}

/**
 * Helper methods to set/get next page id
 */
INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::GetNextPageId() const -> page_id_t { return next_page_id_; }

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::SetNextPageId(page_id_t next_page_id) { next_page_id_ = next_page_id; }

/*
 * Helper method to find and return the key associated with input "index"(a.k.a
 * array offset)
 */
INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::KeyAt(int index) const -> KeyType { return array_[index].first; }

/*
 * Helper method to return the (key, value) pair at "index". Used by iterators.
 */
INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::GetItem(int index) const -> const MappingType & { return array_[index]; }

/**
 * lower_bound: first index in [0, GetSize()] whose key is >= the given key.
 * array_[0, GetSize()) is assumed to be sorted by comparator.
 */
INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::Lookup(const KeyType &key, const KeyComparator &comparator) const -> int {
  int left = 0;
  int right = GetSize() - 1;
  while (left <= right) {
    int mid = left + (right - left) / 2;
    int cmp = comparator(array_[mid].first, key);
    if (cmp < 0) {
      left = mid + 1;
    } else if (cmp > 0) {
      right = mid - 1;
    } else {
      return mid;
    }
  }
  return left;
}

/**
 * Insert (key, value) into the sorted position. Returns the inserted index, or
 * -1 if the key already exists (unique keys only).
 */
INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::Insert(const KeyType &key, const ValueType &value, const KeyComparator &comparator)
    -> int {
  int index = Lookup(key, comparator);
  if (index < GetSize() && comparator(array_[index].first, key) == 0) {
    return -1;
  }
  // move [index, size) right by one to make room
  for (int i = GetSize(); i > index; --i) {
    array_[i] = array_[i - 1];
  }
  array_[index] = MappingType(key, value);
  IncreaseSize(1);
  return index;
}

/**
 * Remove the exact key. Returns the new size, or -1 if the key does not exist.
 */
INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::RemoveAndDeleteRecord(const KeyType &key, const KeyComparator &comparator) -> int {
  int index = Lookup(key, comparator);
  if (index >= GetSize() || comparator(array_[index].first, key) != 0) {
    return -1;
  }
  // move (index, size) left by one
  for (int i = index + 1; i < GetSize(); ++i) {
    array_[i - 1] = array_[i];
  }
  IncreaseSize(-1);
  return GetSize();
}

/**
 * Split: move the upper half [size/2, size) of this page to the empty recipient.
 * The parent separator key / next page id are maintained by the tree layer.
 */
INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::MoveHalfTo(BPlusTreeLeafPage *recipient) {
  int start_index = GetSize() / 2;
  int move_count = GetSize() - start_index;
  for (int i = 0; i < move_count; ++i) {
    recipient->array_[i] = array_[start_index + i];
  }
  recipient->SetSize(move_count);
  SetSize(start_index);
}

/**
 * Merge: append all entries of this page to the end of recipient; this page
 * becomes empty. The tree layer deletes this page afterwards.
 */
INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::MoveAllTo(BPlusTreeLeafPage *recipient) {
  int size = GetSize();
  int recipient_size = recipient->GetSize();
  for (int i = 0; i < size; ++i) {
    recipient->array_[recipient_size + i] = array_[i];
  }
  recipient->IncreaseSize(size);
  SetSize(0);
}

/**
 * Redistribute: move the first entry of this page to the end of recipient.
 * The parent separator key is updated by the tree layer.
 */
INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::MoveFirstToEndOf(BPlusTreeLeafPage *recipient) {
  int size = GetSize();
  recipient->array_[recipient->GetSize()] = array_[0];
  recipient->IncreaseSize(1);
  for (int i = 1; i < size; ++i) {
    array_[i - 1] = array_[i];
  }
  IncreaseSize(-1);
}

/**
 * Redistribute: move the last entry of this page to the beginning of recipient.
 * The parent separator key is updated by the tree layer.
 */
INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::MoveLastToBeginningOf(BPlusTreeLeafPage *recipient) {
  int size = GetSize();
  MappingType last_item = array_[size - 1];
  // shift recipient's entries right by one to make room at index 0
  for (int i = recipient->GetSize(); i > 0; --i) {
    recipient->array_[i] = recipient->array_[i - 1];
  }
  recipient->array_[0] = last_item;
  recipient->IncreaseSize(1);
  IncreaseSize(-1);
}

template class BPlusTreeLeafPage<GenericKey<4>, RID, GenericComparator<4>>;
template class BPlusTreeLeafPage<GenericKey<8>, RID, GenericComparator<8>>;
template class BPlusTreeLeafPage<GenericKey<16>, RID, GenericComparator<16>>;
template class BPlusTreeLeafPage<GenericKey<32>, RID, GenericComparator<32>>;
template class BPlusTreeLeafPage<GenericKey<64>, RID, GenericComparator<64>>;
}  // namespace bustub
