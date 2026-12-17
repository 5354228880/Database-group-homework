//===----------------------------------------------------------------------===//
//
//                         CMU-DB Project (15-445/645)
//                         ***DO NO SHARE PUBLICLY***
//
// Identification: src/include/page/b_plus_tree_internal_page.h
//
// Copyright (c) 2018, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//
#pragma once

#include <queue>

#include "storage/page/b_plus_tree_page.h"

namespace bustub {

#define B_PLUS_TREE_INTERNAL_PAGE_TYPE BPlusTreeInternalPage<KeyType, ValueType, KeyComparator>
#define INTERNAL_PAGE_HEADER_SIZE 24
#define INTERNAL_PAGE_SIZE ((BUSTUB_PAGE_SIZE - INTERNAL_PAGE_HEADER_SIZE) / (sizeof(MappingType)))
/**
 * Store n indexed keys and n+1 child pointers (page_id) within internal page.
 * Pointer PAGE_ID(i) points to a subtree in which all keys K satisfy:
 * K(i) <= K < K(i+1).
 * NOTE: since the number of keys does not equal to number of child pointers,
 * the first key always remains invalid. That is to say, any search/lookup
 * should ignore the first key.
 *
 * Internal page format (keys are stored in increasing order):
 *  --------------------------------------------------------------------------
 * | HEADER | KEY(1)+PAGE_ID(1) | KEY(2)+PAGE_ID(2) | ... | KEY(n)+PAGE_ID(n) |
 *  --------------------------------------------------------------------------
 */
INDEX_TEMPLATE_ARGUMENTS
class BPlusTreeInternalPage : public BPlusTreePage {
 public:
  // must call initialize method after "create" a new node
  void Init(page_id_t page_id, page_id_t parent_id = INVALID_PAGE_ID, int max_size = INTERNAL_PAGE_SIZE);

  auto KeyAt(int index) const -> KeyType;
  void SetKeyAt(int index, const KeyType &key);
  auto ValueAt(int index) const -> ValueType;

  // ===== P2 contract: see docs/p2-division-and-contract.md =====
  // Set child page id at index. Modifies array_[index].second.
  void SetValueAt(int index, const ValueType &value);
  // Return child index to follow: largest i with KeyAt(i) <= key.
  // KeyAt(0) is always ignored. Returns [0, GetSize()-1].
  auto Lookup(const KeyType &key, const KeyComparator &comparator) const -> int;
  // New root with two children: value[0]=old_value, key[1]=new_key, value[1]=new_value.
  void PopulateNewRoot(const ValueType &old_value, const KeyType &new_key, const ValueType &new_value);
  // Insert (new_key, new_value) right after old_value; returns new index or -1.
  auto InsertNodeAfter(const ValueType &old_value, const ValueType &new_value, const KeyType &new_key) -> int;
  // Remove entry at index. If index==0, key[0] becomes invalid (Lookup ignores it).
  void RemoveAt(int index);
  // Split: move the upper half to recipient; middle_key becomes recipient's key[0].
  // Does NOT touch parent_page_id_; the tree layer owns it.
  void MoveHalfTo(BPlusTreeInternalPage *recipient, const KeyType &middle_key);
  // Merge: append this page's entries to recipient using middle_key as the first key.
  void MoveAllTo(BPlusTreeInternalPage *recipient, const KeyType &middle_key);
  // Redistribute one entry; middle_key is supplied by the tree layer.
  void MoveFirstToEndOf(BPlusTreeInternalPage *recipient, const KeyType &middle_key);
  void MoveLastToBeginningOf(BPlusTreeInternalPage *recipient, const KeyType &middle_key);

 private:
  // Flexible array member for page data.
  MappingType array_[1];
};
}  // namespace bustub
