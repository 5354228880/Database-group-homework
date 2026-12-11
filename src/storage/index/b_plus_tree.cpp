#include <string>

#include "common/exception.h"
#include "common/logger.h"
#include "common/rid.h"
#include "storage/index/b_plus_tree.h"
#include "storage/page/header_page.h"

namespace bustub {
INDEX_TEMPLATE_ARGUMENTS
BPLUSTREE_TYPE::BPlusTree(std::string name, BufferPoolManager *buffer_pool_manager, const KeyComparator &comparator,
                          int leaf_max_size, int internal_max_size)
    : index_name_(std::move(name)),
      root_page_id_(INVALID_PAGE_ID),
      buffer_pool_manager_(buffer_pool_manager),
      comparator_(comparator),
      leaf_max_size_(leaf_max_size),
      internal_max_size_(internal_max_size) {}

/*
 * Helper function to decide whether current b+tree is empty
 */
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::IsEmpty() const -> bool { return root_page_id_ == INVALID_PAGE_ID; }
/*****************************************************************************
 * SEARCH
 *****************************************************************************/
/*
 * Return the only value that associated with input key
 * This method is used for point query
 * @return : true means key exists
 */
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::GetValue(const KeyType &key, std::vector<ValueType> *result, Transaction *transaction) -> bool {
  if (IsEmpty()) {
    return false;
  }

  Page *page = FindLeafPage(key, Operation::Read, transaction);
  if (page == nullptr) {
    return false;
  }

  auto *leaf = reinterpret_cast<LeafPage *>(page->GetData());
  const int index = leaf->Lookup(key, comparator_);

  bool found = false;
  if (index < leaf->GetSize() && comparator_(leaf->KeyAt(index), key) == 0) {
    result->push_back(leaf->GetItem(index).second);  // 只 push_back，不 clear
    found = true;
  }

  buffer_pool_manager_->UnpinPage(page->GetPageId(), false);
  return found;
}

/*****************************************************************************
 * INSERTION
 *****************************************************************************/
/*
 * Insert constant key & value pair into b+ tree
 * if current tree is empty, start new tree, update root page id and insert
 * entry, otherwise insert into leaf page.
 * @return: since we only support unique key, if user try to insert duplicate
 * keys return false, otherwise return true.
 */
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Insert(const KeyType &key, const ValueType &value, Transaction *transaction) -> bool {
  std::scoped_lock<std::mutex> guard(root_latch_);
  Transaction dummy(0);
  Transaction *txn = (transaction != nullptr) ? transaction : &dummy;

  if (IsEmpty()) {
    StartNewTree(key, value);
    return true;
  }

  Page *page = FindLeafPage(key, Operation::Insert, txn);
  if (page == nullptr) {
    ReleaseLatchFromQueue(txn);
    return false;
  }

  auto *leaf = reinterpret_cast<LeafPage *>(page->GetData());
  const int index = leaf->Lookup(key, comparator_);
  if (index < leaf->GetSize() && comparator_(leaf->KeyAt(index), key) == 0) {
    ReleaseLatchFromQueue(txn);
    return false;
  }

  if (leaf->GetSize() < leaf->GetMaxSize()) {
    InsertIntoLeaf(leaf, key, value);
  } else {
    InsertIntoLeafAfterSplitting(leaf, key, value, txn);
  }

  ReleaseLatchFromQueue(txn);
  return true;
}

INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::StartNewTree(const KeyType &key, const ValueType &value) {
  page_id_t page_id;
  Page *page = buffer_pool_manager_->NewPage(&page_id);
  if (page == nullptr) {
    return;
  }

  auto *leaf = reinterpret_cast<LeafPage *>(page->GetData());
  leaf->Init(page_id, INVALID_PAGE_ID, leaf_max_size_);
  leaf->Insert(key, value, comparator_);

  root_page_id_ = page_id;
  UpdateRootPageId(1);  // 第一次建树：在 header page 里插入记录

  buffer_pool_manager_->UnpinPage(page_id, true);
}

INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::InsertIntoLeaf(LeafPage *leaf, const KeyType &key, const ValueType &value) -> bool {
  return leaf->Insert(key, value, comparator_) >= 0;
}

INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::InsertIntoLeafAfterSplitting(LeafPage *old_leaf, const KeyType &key, const ValueType &value,
                                                  Transaction *transaction) {
  page_id_t new_leaf_id;
  Page *new_leaf_page = buffer_pool_manager_->NewPage(&new_leaf_id);
  if (new_leaf_page == nullptr) {
    return;
  }
  auto *new_leaf = reinterpret_cast<LeafPage *>(new_leaf_page->GetData());
  new_leaf->Init(new_leaf_id, old_leaf->GetParentPageId(), leaf_max_size_);

  old_leaf->MoveHalfTo(new_leaf);  // 后半搬到新页

  // 叶链表：old -> new -> old 原来的 next
  new_leaf->SetNextPageId(old_leaf->GetNextPageId());
  old_leaf->SetNextPageId(new_leaf_id);

  // 提升给父页的分隔 key = 新叶的第一个 key
  const KeyType middle_key = new_leaf->KeyAt(0);

  if (comparator_(key, middle_key) < 0) {
    old_leaf->Insert(key, value, comparator_);
  } else {
    new_leaf->Insert(key, value, comparator_);
  }

  InsertIntoParent(old_leaf, middle_key, new_leaf, transaction);

  buffer_pool_manager_->UnpinPage(new_leaf_id, true);
}

INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::InsertIntoParent(BPlusTreePage *old_node, const KeyType &key, BPlusTreePage *new_node,
                                      Transaction *transaction) {
  // 情况一：old_node 是根 -> 建新根
  if (old_node->IsRootPage()) {
    page_id_t new_root_id;
    Page *new_root_page = buffer_pool_manager_->NewPage(&new_root_id);
    if (new_root_page == nullptr) {
      return;
    }
    auto *new_root = reinterpret_cast<InternalPage *>(new_root_page->GetData());
    new_root->Init(new_root_id, INVALID_PAGE_ID, internal_max_size_);
    new_root->PopulateNewRoot(old_node->GetPageId(), key, new_node->GetPageId());

    old_node->SetParentPageId(new_root_id);
    new_node->SetParentPageId(new_root_id);
    root_page_id_ = new_root_id;
    UpdateRootPageId(0);

    buffer_pool_manager_->UnpinPage(new_root_id, true);
    return;
  }

  // 情况二：拿父页
  const page_id_t parent_id = old_node->GetParentPageId();
  Page *parent_page = buffer_pool_manager_->FetchPage(parent_id);
  if (parent_page == nullptr) {
    return;
  }
  auto *parent = reinterpret_cast<InternalPage *>(parent_page->GetData());

  if (parent->GetSize() < parent->GetMaxSize()) {
    parent->InsertNodeAfter(old_node->GetPageId(), new_node->GetPageId(), key);
    new_node->SetParentPageId(parent_id);
    buffer_pool_manager_->UnpinPage(parent_id, true);
    return;
  }

  // 情况三：父页满 -> 先分裂，再插
  page_id_t new_internal_id;
  Page *new_internal_page = buffer_pool_manager_->NewPage(&new_internal_id);
  if (new_internal_page == nullptr) {
    buffer_pool_manager_->UnpinPage(parent_id, false);
    return;
  }
  auto *new_internal = reinterpret_cast<InternalPage *>(new_internal_page->GetData());
  new_internal->Init(new_internal_id, parent->GetParentPageId(), internal_max_size_);

  const KeyType middle_key = parent->KeyAt(parent->GetSize() / 2);
  parent->MoveHalfTo(new_internal, middle_key);

  // 被搬走的孩子，父指针改成 new_internal
  for (int i = 0; i < new_internal->GetSize(); i++) {
    const page_id_t child_id = new_internal->ValueAt(i);
    Page *child_page = buffer_pool_manager_->FetchPage(child_id);
    if (child_page != nullptr) {
      reinterpret_cast<BPlusTreePage *>(child_page->GetData())->SetParentPageId(new_internal_id);
      buffer_pool_manager_->UnpinPage(child_id, true);
    }
  }

  if (GetIndex(parent, old_node->GetPageId()) >= 0) {
    parent->InsertNodeAfter(old_node->GetPageId(), new_node->GetPageId(), key);
    new_node->SetParentPageId(parent_id);
  } else {
    new_internal->InsertNodeAfter(old_node->GetPageId(), new_node->GetPageId(), key);
    new_node->SetParentPageId(new_internal_id);
  }

  InsertIntoParent(parent, middle_key, new_internal, transaction);

  buffer_pool_manager_->UnpinPage(parent_id, true);
  buffer_pool_manager_->UnpinPage(new_internal_id, true);
}

INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::GetIndex(BPlusTreePage *parent, page_id_t value) -> int {
  auto *internal = reinterpret_cast<InternalPage *>(parent);
  for (int i = 0; i < internal->GetSize(); i++) {
    if (internal->ValueAt(i) == value) {
      return i;
    }
  }
  return -1;
}

/*****************************************************************************
 * REMOVE
 *****************************************************************************/
/*
 * Delete key & value pair associated with input key
 * If current tree is empty, return immediately.
 * If not, User needs to first find the right leaf page as deletion target, then
 * delete entry from leaf page. Remember to deal with redistribute or merge if
 * necessary.
 */
INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::Remove(const KeyType &key, Transaction *transaction) {
  std::scoped_lock<std::mutex> guard(root_latch_);
  Transaction dummy(0);
  Transaction *txn = (transaction != nullptr) ? transaction : &dummy;

  if (IsEmpty()) {
    return;
  }

  Page *page = FindLeafPage(key, Operation::Delete, txn);
  if (page == nullptr) {
    ReleaseLatchFromQueue(txn);
    return;
  }

  auto *leaf = reinterpret_cast<LeafPage *>(page->GetData());
  const int new_size = leaf->RemoveAndDeleteRecord(key, comparator_);
  if (new_size < 0) {
    ReleaseLatchFromQueue(txn);
    return;
  }

  if (new_size < leaf->GetMinSize()) {
    CoalesceOrRedistribute(leaf, txn);
  }

  ReleaseLatchFromQueue(txn);
}

INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::CoalesceOrRedistribute(BPlusTreePage *node, Transaction *transaction) {
  // 根页：先从 page set 摘出来放锁，再交给 AdjustRoot（它会自己 Fetch）
  if (node->IsRootPage()) {
    Page *root_page = buffer_pool_manager_->FetchPage(node->GetPageId());
    if (root_page != nullptr) {
      RemovePageFromQueue(transaction, root_page);
      buffer_pool_manager_->UnpinPage(root_page->GetPageId(), true);
    }
    AdjustRoot();
    return;
  }

  const page_id_t node_id = node->GetPageId();
  const page_id_t parent_id = node->GetParentPageId();
  Page *parent_page = buffer_pool_manager_->FetchPage(parent_id);  // 父页已在 page set 中持锁
  if (parent_page == nullptr) {
    return;
  }
  auto *parent = reinterpret_cast<InternalPage *>(parent_page->GetData());
  const int index = GetIndex(parent, node_id);
  if (index < 0) {
    buffer_pool_manager_->UnpinPage(parent_id, false);
    return;
  }

  // index == 0 时 node 是最左孩子，只能向右兄弟借；否则借左兄弟
  const bool is_leftmost = (index == 0);
  const page_id_t neighbor_id = is_leftmost ? parent->ValueAt(1) : parent->ValueAt(index - 1);
  Page *neighbor_page = buffer_pool_manager_->FetchPage(neighbor_id);
  if (neighbor_page == nullptr) {
    buffer_pool_manager_->UnpinPage(parent_id, false);
    return;
  }
  neighbor_page->WLatch();
  auto *neighbor = reinterpret_cast<BPlusTreePage *>(neighbor_page->GetData());

  // 兄弟有富余：借一个，不删页
  if (neighbor->GetSize() > neighbor->GetMinSize()) {
    Redistribute(neighbor, node, index);
    neighbor_page->WUnlatch();
    buffer_pool_manager_->UnpinPage(neighbor_id, true);
    buffer_pool_manager_->UnpinPage(parent_id, true);
    return;
  }

  // 兄弟也刚好半满：合并（只改内容，不删页）
  Coalesce(neighbor, node, index, transaction);

  // 右边的页要被删除
  const page_id_t dead_id = is_leftmost ? neighbor_id : node_id;
  if (dead_id == neighbor_id) {
    neighbor_page->WUnlatch();
    buffer_pool_manager_->UnpinPage(dead_id, true);
    buffer_pool_manager_->DeletePage(dead_id);
  } else {
    Page *dead_page = buffer_pool_manager_->FetchPage(dead_id);
    if (dead_page != nullptr) {
      RemovePageFromQueue(transaction, dead_page);     // 解锁 + unpin（page set 里的那次）
      buffer_pool_manager_->UnpinPage(dead_id, true);  // 放掉本次 Fetch 的 pin
      buffer_pool_manager_->DeletePage(dead_id);
    }
    neighbor_page->WUnlatch();
    buffer_pool_manager_->UnpinPage(neighbor_id, true);
  }

  // 父页：可能缩根，也可能欠载
  if (parent->IsRootPage() && parent->GetSize() == 1) {
    Page *pp = buffer_pool_manager_->FetchPage(parent_id);
    if (pp != nullptr) {
      RemovePageFromQueue(transaction, pp);
      buffer_pool_manager_->UnpinPage(parent_id, true);
    }
    AdjustRoot();
  } else if (parent->GetSize() < parent->GetMinSize()) {
    buffer_pool_manager_->UnpinPage(parent_id, true);
    CoalesceOrRedistribute(parent, transaction);
  } else {
    buffer_pool_manager_->UnpinPage(parent_id, true);
  }
}

INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::Coalesce(BPlusTreePage *neighbor_node, BPlusTreePage *node, int index,
                              Transaction *transaction) {
  (void)transaction;

  // 统一成"右边的页并入左边的页"，保证 key 顺序
  const bool is_leftmost = (index == 0);
  BPlusTreePage *left = is_leftmost ? node : neighbor_node;
  BPlusTreePage *right = is_leftmost ? neighbor_node : node;
  const page_id_t left_id = left->GetPageId();
  const page_id_t parent_id = left->GetParentPageId();

  Page *parent_page = buffer_pool_manager_->FetchPage(parent_id);
  if (parent_page == nullptr) {
    return;
  }
  auto *parent = reinterpret_cast<InternalPage *>(parent_page->GetData());
  const int right_index = is_leftmost ? 1 : index;
  const KeyType middle_key = parent->KeyAt(right_index);

  if (left->IsLeafPage()) {
    auto *l = reinterpret_cast<LeafPage *>(left);
    auto *r = reinterpret_cast<LeafPage *>(right);
    r->MoveAllTo(l);
    l->SetNextPageId(r->GetNextPageId());  // 接上叶链表
  } else {
    auto *l = reinterpret_cast<InternalPage *>(left);
    auto *r = reinterpret_cast<InternalPage *>(right);
    r->MoveAllTo(l, middle_key);
    // 被搬过来的孩子，父指针改成 left
    for (int i = 0; i < l->GetSize(); i++) {
      const page_id_t child_id = l->ValueAt(i);
      Page *child_page = buffer_pool_manager_->FetchPage(child_id);
      if (child_page != nullptr) {
        reinterpret_cast<BPlusTreePage *>(child_page->GetData())->SetParentPageId(left_id);
        buffer_pool_manager_->UnpinPage(child_id, true);
      }
    }
  }

  parent->RemoveAt(right_index);
  buffer_pool_manager_->UnpinPage(parent_id, true);
}

INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::Redistribute(BPlusTreePage *neighbor_node, BPlusTreePage *node, int index) {
  const bool is_leftmost = (index == 0);
  const page_id_t parent_id = node->GetParentPageId();
  Page *parent_page = buffer_pool_manager_->FetchPage(parent_id);
  if (parent_page == nullptr) {
    return;
  }
  auto *parent = reinterpret_cast<InternalPage *>(parent_page->GetData());

  if (node->IsLeafPage()) {
    auto *n = reinterpret_cast<LeafPage *>(node);
    auto *nb = reinterpret_cast<LeafPage *>(neighbor_node);
    if (is_leftmost) {
      nb->MoveFirstToEndOf(n);           // 右兄弟的第一个给 node
      parent->SetKeyAt(1, nb->KeyAt(0));  // 分隔 key = 右兄弟新的第一个 key
    } else {
      nb->MoveLastToBeginningOf(n);      // 左兄弟的最后一个给 node
      parent->SetKeyAt(index, n->KeyAt(0));  // 分隔 key = node 新的第一个 key
    }
  } else {
    auto *n = reinterpret_cast<InternalPage *>(node);
    auto *nb = reinterpret_cast<InternalPage *>(neighbor_node);
    if (is_leftmost) {
      nb->MoveFirstToEndOf(n, parent->KeyAt(1));
      parent->SetKeyAt(1, nb->KeyAt(0));
    } else {
      nb->MoveLastToBeginningOf(n, parent->KeyAt(index));
      parent->SetKeyAt(index, n->KeyAt(0));
    }
    // 被搬过来的孩子，父指针改成 node
    for (int i = 0; i < n->GetSize(); i++) {
      const page_id_t child_id = n->ValueAt(i);
      Page *child_page = buffer_pool_manager_->FetchPage(child_id);
      if (child_page != nullptr) {
        reinterpret_cast<BPlusTreePage *>(child_page->GetData())->SetParentPageId(n->GetPageId());
        buffer_pool_manager_->UnpinPage(child_id, true);
      }
    }
  }

  buffer_pool_manager_->UnpinPage(parent_id, true);
}

INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::AdjustRoot() {
  if (root_page_id_ == INVALID_PAGE_ID) {
    return;
  }

  const page_id_t root_id = root_page_id_;
  Page *root_page = buffer_pool_manager_->FetchPage(root_id);
  if (root_page == nullptr) {
    return;
  }
  auto *root = reinterpret_cast<BPlusTreePage *>(root_page->GetData());

  // 内部根只剩一个孩子：把唯一的孩子提升为新根
  if (!root->IsLeafPage() && root->GetSize() == 1) {
    auto *internal = reinterpret_cast<InternalPage *>(root);
    const page_id_t new_root_id = internal->ValueAt(0);
    root_page_id_ = new_root_id;

    Page *new_root_page = buffer_pool_manager_->FetchPage(new_root_id);
    if (new_root_page != nullptr) {
      reinterpret_cast<BPlusTreePage *>(new_root_page->GetData())->SetParentPageId(INVALID_PAGE_ID);
      buffer_pool_manager_->UnpinPage(new_root_id, true);
    }

    buffer_pool_manager_->UnpinPage(root_id, false);
    buffer_pool_manager_->DeletePage(root_id);
    UpdateRootPageId(0);
    return;
  }

  // 叶根空了：整棵树变空
  if (root->IsLeafPage() && root->GetSize() == 0) {
    root_page_id_ = INVALID_PAGE_ID;
    buffer_pool_manager_->UnpinPage(root_id, false);
    buffer_pool_manager_->DeletePage(root_id);
    return;
  }

  buffer_pool_manager_->UnpinPage(root_id, false);
}

INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::ReleaseLatchFromQueue(Transaction *transaction) {
  if (transaction == nullptr) {
    return;
  }
  auto page_set = transaction->GetPageSet();
  while (!page_set->empty()) {
    Page *page = page_set->front();
    page_set->pop_front();
    page->WUnlatch();
    buffer_pool_manager_->UnpinPage(page->GetPageId(), true);
  }
}

INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::RemovePageFromQueue(Transaction *transaction, Page *page) {
  if (transaction == nullptr || page == nullptr) {
    return;
  }
  auto page_set = transaction->GetPageSet();
  for (auto it = page_set->begin(); it != page_set->end(); ++it) {
    if (*it == page) {
      page_set->erase(it);
      page->WUnlatch();
      buffer_pool_manager_->UnpinPage(page->GetPageId(), true);
      return;
    }
  }
}


/*****************************************************************************
 * INDEX ITERATOR
 *****************************************************************************/
/*
 * Input parameter is void, find the leftmost leaf page first, then construct
 * index iterator
 * @return : index iterator
 */
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Begin() -> INDEXITERATOR_TYPE {
  Page *page = FindLeftmostLeafPage();
  if (page == nullptr) {
    return End();
  }
  auto *leaf = reinterpret_cast<LeafPage *>(page->GetData());
  if (leaf->GetSize() == 0) {
    buffer_pool_manager_->UnpinPage(page->GetPageId(), false);
    return End();
  }
  // 迭代器接管这个 pin，调用方不要再手动 unpin
  return INDEXITERATOR_TYPE(buffer_pool_manager_, page, 0);
}

/*
 * Input parameter is low key, find the leaf page that contains the input key
 * first, then construct index iterator
 * @return : index iterator
 */
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Begin(const KeyType &key) -> INDEXITERATOR_TYPE {
  Page *page = FindLeafPage(key, Operation::Read);
  if (page == nullptr) {
    return End();
  }
  auto *leaf = reinterpret_cast<LeafPage *>(page->GetData());
  int index = leaf->Lookup(key, comparator_);

  // 落在叶尾之后：沿叶链表往后找，直到找到非空叶或到尽头
  while (index >= leaf->GetSize()) {
    const page_id_t next_id = leaf->GetNextPageId();
    buffer_pool_manager_->UnpinPage(page->GetPageId(), false);
    if (next_id == INVALID_PAGE_ID) {
      return End();
    }
    page = buffer_pool_manager_->FetchPage(next_id);
    if (page == nullptr) {
      return End();
    }
    leaf = reinterpret_cast<LeafPage *>(page->GetData());
    index = 0;
  }

  return INDEXITERATOR_TYPE(buffer_pool_manager_, page, index);
}

/*
 * Input parameter is void, construct an index iterator representing the end
 * of the key/value pair in the leaf node
 * @return : index iterator
 */
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::End() -> INDEXITERATOR_TYPE { return INDEXITERATOR_TYPE(); }

/**
 * @return Page id of the root of this tree
 */
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::GetRootPageId() -> page_id_t { return root_page_id_; }

/*****************************************************************************
 * UTILITIES AND DEBUG
 *****************************************************************************/
/*
 * Update/Insert root page id in header page(where page_id = 0, header_page is
 * defined under include/page/header_page.h)
 * Call this method everytime root page id is changed.
 * @parameter: insert_record      default value is false. When set to true,
 * insert a record <index_name, root_page_id> into header page instead of
 * updating it.
 */
INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::UpdateRootPageId(int insert_record) {
  auto *header_page = static_cast<HeaderPage *>(buffer_pool_manager_->FetchPage(HEADER_PAGE_ID));
  if (insert_record != 0) {
    // create a new record<index_name + root_page_id> in header_page
    header_page->InsertRecord(index_name_, root_page_id_);
  } else {
    // update root_page_id in header_page
    header_page->UpdateRecord(index_name_, root_page_id_);
  }
  buffer_pool_manager_->UnpinPage(HEADER_PAGE_ID, true);
}

/*****************************************************************************
 * SEARCH HELPERS
 *****************************************************************************/
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::FindLeafPage(const KeyType &key, Operation op, Transaction *transaction) -> Page * {
  // ---------- 读路径：RLatch crabbing，拿到子页就放父页 ----------
  if (op == Operation::Read) {
    root_latch_.lock();
    if (root_page_id_ == INVALID_PAGE_ID) {
      root_latch_.unlock();
      return nullptr;
    }
    Page *page = buffer_pool_manager_->FetchPage(root_page_id_);
    if (page == nullptr) {
      root_latch_.unlock();
      return nullptr;
    }
    page->RLatch();
    root_latch_.unlock();

    auto *node = reinterpret_cast<BPlusTreePage *>(page->GetData());
    while (!node->IsLeafPage()) {
      auto *internal = reinterpret_cast<InternalPage *>(node);
      const page_id_t child_id = internal->ValueAt(internal->Lookup(key, comparator_));
      Page *child_page = buffer_pool_manager_->FetchPage(child_id);
      if (child_page == nullptr) {
        page->RUnlatch();
        buffer_pool_manager_->UnpinPage(page->GetPageId(), false);
        return nullptr;
      }
      child_page->RLatch();
      page->RUnlatch();
      buffer_pool_manager_->UnpinPage(page->GetPageId(), false);
      page = child_page;
      node = reinterpret_cast<BPlusTreePage *>(page->GetData());
    }
    page->RUnlatch();  // 返回叶页时只 pin，不持锁
    return page;
  }

  // ---------- 写路径：WLatch 自上而下，全程持有，由 ReleaseLatchFromQueue 统一释放 ----------
  // 调用方已持有 root_latch_，同一时刻只有一个写线程在改树
  if (root_page_id_ == INVALID_PAGE_ID || transaction == nullptr) {
    return nullptr;
  }

  Page *page = buffer_pool_manager_->FetchPage(root_page_id_);
  if (page == nullptr) {
    return nullptr;
  }
  page->WLatch();
  transaction->AddIntoPageSet(page);

  auto *node = reinterpret_cast<BPlusTreePage *>(page->GetData());
  while (!node->IsLeafPage()) {
    auto *internal = reinterpret_cast<InternalPage *>(node);
    const page_id_t child_id = internal->ValueAt(internal->Lookup(key, comparator_));
    Page *child_page = buffer_pool_manager_->FetchPage(child_id);
    if (child_page == nullptr) {
      return page;
    }
    child_page->WLatch();
    page = child_page;
    transaction->AddIntoPageSet(page);
    node = reinterpret_cast<BPlusTreePage *>(page->GetData());
  }
  return page;
}

INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::FindLeftmostLeafPage() -> Page * {
  if (root_page_id_ == INVALID_PAGE_ID) {
    return nullptr;
  }

  Page *page = buffer_pool_manager_->FetchPage(root_page_id_);
  if (page == nullptr) {
    return nullptr;
  }

  auto *node = reinterpret_cast<BPlusTreePage *>(page->GetData());
  while (!node->IsLeafPage()) {
    auto *internal = reinterpret_cast<InternalPage *>(node);
    const page_id_t child_id = internal->ValueAt(0);
    buffer_pool_manager_->UnpinPage(page->GetPageId(), false);
    page = buffer_pool_manager_->FetchPage(child_id);
    if (page == nullptr) {
      return nullptr;
    }
    node = reinterpret_cast<BPlusTreePage *>(page->GetData());
  }
  return page;
}

/*
 * This method is used for test only
 * Read data from file and insert one by one
 */
INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::InsertFromFile(const std::string &file_name, Transaction *transaction) {
  int64_t key;
  std::ifstream input(file_name);
  while (input) {
    input >> key;

    KeyType index_key;
    index_key.SetFromInteger(key);
    RID rid(key);
    Insert(index_key, rid, transaction);
  }
}
/*
 * This method is used for test only
 * Read data from file and remove one by one
 */
INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::RemoveFromFile(const std::string &file_name, Transaction *transaction) {
  int64_t key;
  std::ifstream input(file_name);
  while (input) {
    input >> key;
    KeyType index_key;
    index_key.SetFromInteger(key);
    Remove(index_key, transaction);
  }
}

/**
 * This method is used for debug only, You don't need to modify
 */
INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::Draw(BufferPoolManager *bpm, const std::string &outf) {
  if (IsEmpty()) {
    LOG_WARN("Draw an empty tree");
    return;
  }
  std::ofstream out(outf);
  out << "digraph G {" << std::endl;
  ToGraph(reinterpret_cast<BPlusTreePage *>(bpm->FetchPage(root_page_id_)->GetData()), bpm, out);
  out << "}" << std::endl;
  out.flush();
  out.close();
}

/**
 * This method is used for debug only, You don't need to modify
 */
INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::Print(BufferPoolManager *bpm) {
  if (IsEmpty()) {
    LOG_WARN("Print an empty tree");
    return;
  }
  ToString(reinterpret_cast<BPlusTreePage *>(bpm->FetchPage(root_page_id_)->GetData()), bpm);
}

/**
 * This method is used for debug only, You don't need to modify
 * @tparam KeyType
 * @tparam ValueType
 * @tparam KeyComparator
 * @param page
 * @param bpm
 * @param out
 */
INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::ToGraph(BPlusTreePage *page, BufferPoolManager *bpm, std::ofstream &out) const {
  std::string leaf_prefix("LEAF_");
  std::string internal_prefix("INT_");
  if (page->IsLeafPage()) {
    auto *leaf = reinterpret_cast<LeafPage *>(page);
    // Print node name
    out << leaf_prefix << leaf->GetPageId();
    // Print node properties
    out << "[shape=plain color=green ";
    // Print data of the node
    out << "label=<<TABLE BORDER=\"0\" CELLBORDER=\"1\" CELLSPACING=\"0\" CELLPADDING=\"4\">\n";
    // Print data
    out << "<TR><TD COLSPAN=\"" << leaf->GetSize() << "\">P=" << leaf->GetPageId() << "</TD></TR>\n";
    out << "<TR><TD COLSPAN=\"" << leaf->GetSize() << "\">"
        << "max_size=" << leaf->GetMaxSize() << ",min_size=" << leaf->GetMinSize() << ",size=" << leaf->GetSize()
        << "</TD></TR>\n";
    out << "<TR>";
    for (int i = 0; i < leaf->GetSize(); i++) {
      out << "<TD>" << leaf->KeyAt(i) << "</TD>\n";
    }
    out << "</TR>";
    // Print table end
    out << "</TABLE>>];\n";
    // Print Leaf node link if there is a next page
    if (leaf->GetNextPageId() != INVALID_PAGE_ID) {
      out << leaf_prefix << leaf->GetPageId() << " -> " << leaf_prefix << leaf->GetNextPageId() << ";\n";
      out << "{rank=same " << leaf_prefix << leaf->GetPageId() << " " << leaf_prefix << leaf->GetNextPageId() << "};\n";
    }

    // Print parent links if there is a parent
    if (leaf->GetParentPageId() != INVALID_PAGE_ID) {
      out << internal_prefix << leaf->GetParentPageId() << ":p" << leaf->GetPageId() << " -> " << leaf_prefix
          << leaf->GetPageId() << ";\n";
    }
  } else {
    auto *inner = reinterpret_cast<InternalPage *>(page);
    // Print node name
    out << internal_prefix << inner->GetPageId();
    // Print node properties
    out << "[shape=plain color=pink ";  // why not?
    // Print data of the node
    out << "label=<<TABLE BORDER=\"0\" CELLBORDER=\"1\" CELLSPACING=\"0\" CELLPADDING=\"4\">\n";
    // Print data
    out << "<TR><TD COLSPAN=\"" << inner->GetSize() << "\">P=" << inner->GetPageId() << "</TD></TR>\n";
    out << "<TR><TD COLSPAN=\"" << inner->GetSize() << "\">"
        << "max_size=" << inner->GetMaxSize() << ",min_size=" << inner->GetMinSize() << ",size=" << inner->GetSize()
        << "</TD></TR>\n";
    out << "<TR>";
    for (int i = 0; i < inner->GetSize(); i++) {
      out << "<TD PORT=\"p" << inner->ValueAt(i) << "\">";
      if (i > 0) {
        out << inner->KeyAt(i);
      } else {
        out << " ";
      }
      out << "</TD>\n";
    }
    out << "</TR>";
    // Print table end
    out << "</TABLE>>];\n";
    // Print Parent link
    if (inner->GetParentPageId() != INVALID_PAGE_ID) {
      out << internal_prefix << inner->GetParentPageId() << ":p" << inner->GetPageId() << " -> " << internal_prefix
          << inner->GetPageId() << ";\n";
    }
    // Print leaves
    for (int i = 0; i < inner->GetSize(); i++) {
      auto child_page = reinterpret_cast<BPlusTreePage *>(bpm->FetchPage(inner->ValueAt(i))->GetData());
      ToGraph(child_page, bpm, out);
      if (i > 0) {
        auto sibling_page = reinterpret_cast<BPlusTreePage *>(bpm->FetchPage(inner->ValueAt(i - 1))->GetData());
        if (!sibling_page->IsLeafPage() && !child_page->IsLeafPage()) {
          out << "{rank=same " << internal_prefix << sibling_page->GetPageId() << " " << internal_prefix
              << child_page->GetPageId() << "};\n";
        }
        bpm->UnpinPage(sibling_page->GetPageId(), false);
      }
    }
  }
  bpm->UnpinPage(page->GetPageId(), false);
}

/**
 * This function is for debug only, you don't need to modify
 * @tparam KeyType
 * @tparam ValueType
 * @tparam KeyComparator
 * @param page
 * @param bpm
 */
INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::ToString(BPlusTreePage *page, BufferPoolManager *bpm) const {
  if (page->IsLeafPage()) {
    auto *leaf = reinterpret_cast<LeafPage *>(page);
    std::cout << "Leaf Page: " << leaf->GetPageId() << " parent: " << leaf->GetParentPageId()
              << " next: " << leaf->GetNextPageId() << std::endl;
    for (int i = 0; i < leaf->GetSize(); i++) {
      std::cout << leaf->KeyAt(i) << ",";
    }
    std::cout << std::endl;
    std::cout << std::endl;
  } else {
    auto *internal = reinterpret_cast<InternalPage *>(page);
    std::cout << "Internal Page: " << internal->GetPageId() << " parent: " << internal->GetParentPageId() << std::endl;
    for (int i = 0; i < internal->GetSize(); i++) {
      std::cout << internal->KeyAt(i) << ": " << internal->ValueAt(i) << ",";
    }
    std::cout << std::endl;
    std::cout << std::endl;
    for (int i = 0; i < internal->GetSize(); i++) {
      ToString(reinterpret_cast<BPlusTreePage *>(bpm->FetchPage(internal->ValueAt(i))->GetData()), bpm);
    }
  }
  bpm->UnpinPage(page->GetPageId(), false);
}

template class BPlusTree<GenericKey<4>, RID, GenericComparator<4>>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>>;
template class BPlusTree<GenericKey<16>, RID, GenericComparator<16>>;
template class BPlusTree<GenericKey<32>, RID, GenericComparator<32>>;
template class BPlusTree<GenericKey<64>, RID, GenericComparator<64>>;

}  // namespace bustub
