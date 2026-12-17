//===----------------------------------------------------------------------===//
//
//                         CMU-DB Project (15-445/645)
//                         ***DO NO SHARE PUBLICLY***
//
// Identification: src/page/b_plus_tree_internal_page.cpp
//
// Copyright (c) 2018, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include <iostream>
#include <sstream>

#include "common/exception.h"
#include "storage/page/b_plus_tree_internal_page.h"

namespace bustub {
/*****************************************************************************
 * HELPER METHODS AND UTILITIES
 *****************************************************************************/
/*
 * Init method after creating a new internal page
 * Including set page type, set current size, set page id, set parent id and set
 * max page size
 */
INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::Init(page_id_t page_id, page_id_t parent_id, int max_size) {
  SetPageType(IndexPageType::INTERNAL_PAGE);
  SetSize(0);
  SetMaxSize(max_size);
  SetParentPageId(parent_id);
  SetPageId(page_id);
}

/*
 * Helper method to get/set the key associated with input "index"(a.k.a
 * array offset)
 */
INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::KeyAt(int index) const -> KeyType { return array_[index].first; }

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::SetKeyAt(int index, const KeyType &key) { array_[index].first = key; }

/*
 * Helper method to get/set the value associated with input "index"(a.k.a array
 * offset)
 */
INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::ValueAt(int index) const -> ValueType { return array_[index].second; }

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::SetValueAt(int index, const ValueType &value) { array_[index].second = value; }

/**
 * Find the child index to descend to for the given key: the largest index i in
 * [0, GetSize() - 1] such that KeyAt(i) <= key. KeyAt(0) is always ignored, so
 * binary search starts at index 1. Returns 0 defensively if size == 0.
 */
INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::Lookup(const KeyType &key, const KeyComparator &comparator) const -> int {
  if (GetSize() <= 1) {
    return 0;
  }
  int left = 1;
  int right = GetSize() - 1;
  int result = 0;
  while (left <= right) {
    int mid = left + (right - left) / 2;
    if (comparator(array_[mid].first, key) <= 0) {
      result = mid;
      left = mid + 1;
    } else {
      right = mid - 1;
    }
  }
  return result;
}

/**
 * Populate a newly created root page with two children and a separator key.
 */
INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::PopulateNewRoot(const ValueType &old_value, const KeyType &new_key,
                                                     const ValueType &new_value) {
  array_[0] = MappingType(KeyType{}, old_value);
  array_[1] = MappingType(new_key, new_value);
  SetSize(2);
}

/**
 * Insert (new_key, new_value) immediately after the entry whose value equals
 * old_value. Returns the inserted index, or -1 if old_value is not found.
 */
INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::InsertNodeAfter(const ValueType &old_value, const ValueType &new_value,
                                                     const KeyType &new_key) -> int {
  int size = GetSize();
  int old_index = -1;
  for (int i = 0; i < size; ++i) {
    if (array_[i].second == old_value) {
      old_index = i;
      break;
    }
  }
  if (old_index == -1) {
    return -1;
  }
  int insert_index = old_index + 1;
  for (int i = size; i > insert_index; --i) {
    array_[i] = array_[i - 1];
  }
  array_[insert_index] = MappingType(new_key, new_value);
  IncreaseSize(1);
  return insert_index;
}

/**
 * Remove the entry at index by shifting (index, size) left by one.
 * If index == 0, clears the new array_[0].first to KeyType{}.
 */
INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::RemoveAt(int index) {
  int size = GetSize();
  if (index < 0 || index >= size) {
    return;
  }
  for (int i = index + 1; i < size; ++i) {
    array_[i - 1] = array_[i];
  }
  IncreaseSize(-1);
  if (index == 0 && GetSize() > 0) {
    array_[0].first = KeyType{};
  }
}

/**
 * Split: move [size/2, size) of this page to recipient, setting
 * recipient->array_[0].first = middle_key. Parent page id is maintained by
 * the tree layer.
 */
INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::MoveHalfTo(BPlusTreeInternalPage *recipient, const KeyType &middle_key) {
  int start_index = GetSize() / 2;
  int move_count = GetSize() - start_index;
  for (int i = 0; i < move_count; ++i) {
    recipient->array_[i] = array_[start_index + i];
  }
  if (move_count > 0) {
    recipient->array_[0].first = middle_key;
  }
  recipient->SetSize(move_count);
  SetSize(start_index);
}

/**
 * Merge: append (middle_key, ValueAt(0)) followed by array_[1..size) to the
 * end of recipient, leaving this page empty. Parent page id is maintained by
 * the tree layer.
 */
INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::MoveAllTo(BPlusTreeInternalPage *recipient, const KeyType &middle_key) {
  int size = GetSize();
  if (size == 0) {
    return;
  }
  int recipient_size = recipient->GetSize();
  recipient->array_[recipient_size] = MappingType(middle_key, array_[0].second);
  for (int i = 1; i < size; ++i) {
    recipient->array_[recipient_size + i] = array_[i];
  }
  recipient->IncreaseSize(size);
  SetSize(0);
}

/**
 * Redistribute: move the first child of this page to the end of recipient
 * using middle_key as its key, and shift (1, size) left by one. The parent
 * separator key is updated by the tree layer.
 */
INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::MoveFirstToEndOf(BPlusTreeInternalPage *recipient, const KeyType &middle_key) {
  int size = GetSize();
  if (size == 0) {
    return;
  }
  recipient->array_[recipient->GetSize()] = MappingType(middle_key, array_[0].second);
  recipient->IncreaseSize(1);
  for (int i = 1; i < size; ++i) {
    array_[i - 1] = array_[i];
  }
  IncreaseSize(-1);
}

/**
 * Redistribute: move the last child of this page to the beginning of recipient
 * (shifting recipient right by one and assigning middle_key as the separator
 * key for recipient's old first child). The parent separator key is updated by
 * the tree layer.
 */
INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::MoveLastToBeginningOf(BPlusTreeInternalPage *recipient,
                                                           const KeyType &middle_key) {
  int size = GetSize();
  if (size == 0) {
    return;
  }
  MappingType last_item = array_[size - 1];
  int recipient_size = recipient->GetSize();
  for (int i = recipient_size; i > 0; --i) {
    recipient->array_[i] = recipient->array_[i - 1];
  }
  if (recipient_size > 0) {
    recipient->array_[1].first = middle_key;
    recipient->array_[0] = last_item;
  } else {
    recipient->array_[0] = MappingType(middle_key, last_item.second);
  }
  recipient->IncreaseSize(1);
  IncreaseSize(-1);
}

// valuetype for internalNode should be page id_t
template class BPlusTreeInternalPage<GenericKey<4>, page_id_t, GenericComparator<4>>;
template class BPlusTreeInternalPage<GenericKey<8>, page_id_t, GenericComparator<8>>;
template class BPlusTreeInternalPage<GenericKey<16>, page_id_t, GenericComparator<16>>;
template class BPlusTreeInternalPage<GenericKey<32>, page_id_t, GenericComparator<32>>;
template class BPlusTreeInternalPage<GenericKey<64>, page_id_t, GenericComparator<64>>;
}  // namespace bustub
