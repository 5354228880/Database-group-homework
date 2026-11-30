# 实验2（B+Tree）四人分工与接口契约

> 适用仓库：`src/`（BusTub 2023.1 框架 + Fall 2022 Project 2 骨架）
> 目标：4 人并行开发，文件写入不重叠；先冻结声明，最后统一集成测试。
> 本文档是接口契约，不是验收标准。中间不设模块验收，只要求各自分支能编译。

---

## 0. 四个模块总览

| 模块 | 负责人 | 覆盖的官方 Task | 只写文件 | 只读依赖 | 预估 |
|---|---|---|---|---|---|
| M1 页面层 | A | Task 1 | 页面 5 个文件 | 无 | 2–3 天 |
| M2 树核心 + 并发 | B | Task 2 + Task 4 | `b_plus_tree.*` | M1 页头、M3 迭代器头 | 7–9 天 |
| M3 迭代器类 | C | Task 3 | `index_iterator.*` | M1 页头 | 1–2 天 |
| M4 集成交付 | D | 测试/报告/提交 | `p2_test.sh`、`result/`、报告 | 全部，只读 | 2–3 天（分散） |

### 0.1 文件所有权矩阵

| 文件 | M1 | M2 | M3 | M4 |
|---|:---:|:---:|:---:|:---:|
| `src/include/storage/page/b_plus_tree_page.h` | 只读 | 只读 | 只读 | 只读 |
| `src/storage/page/b_plus_tree_page.cpp` | **写** | — | — | — |
| `src/include/storage/page/b_plus_tree_leaf_page.h` | **写** | 只读 | 只读 | — |
| `src/storage/page/b_plus_tree_leaf_page.cpp` | **写** | — | — | — |
| `src/include/storage/page/b_plus_tree_internal_page.h` | **写** | 只读 | — | — |
| `src/storage/page/b_plus_tree_internal_page.cpp` | **写** | — | — | — |
| `src/include/storage/index/b_plus_tree.h` | 只读 | **写** | 只读 | — |
| `src/storage/index/b_plus_tree.cpp` | — | **写** | — | — |
| `src/include/storage/index/index_iterator.h` | — | 只读 | **写** | — |
| `src/storage/index/index_iterator.cpp` | — | — | **写** | — |
| `p2_test.sh` / `result/` / 报告 | — | — | — | **写** |


### 0.2 启动顺序（唯一需要同步的一次）

1. 负责人先提交一个 `p2-contract` commit：改头文件加入本文档中的所有声明。`throw` 占位实现**可选**；如果选择不加，开发期只构建 `bustub` 静态库，不链接可执行文件（见 1.9）。这是一次性动作，不算并行写入。
2. 其他三组从 `p2-contract` commit 拉分支：
   - `p2/pages`（M1）
   - `p2/tree`（M2）
   - `p2/iterator`（M3）
   - `p2/integration`（M4）
3. 之后完全并行，不再设中间验收。
4. 合并顺序：`p2/pages` → `p2/iterator` → `p2/tree` → `p2/integration`。每合一个先编译，最后统一跑测试。


---

## 1. 公共约定

### 1.1 页布局

- `BPlusTreePage` 是所有页的公共头，固定 24 字节：`page_type_`、`lsn_`、`size_`、`max_size_`、`parent_page_id_`、`page_id_`。
- `BPlusTreeLeafPage` 在公共头后多一个 `next_page_id_`，合计 28 字节；随后是柔性数组 `MappingType array_[1]`。
- `BPlusTreeInternalPage` 在公共头后直接是 `MappingType array_[1]`。
- 不要加虚函数、不要改字段顺序、不要改字段类型；`MappingType` 固定为 `std::pair<KeyType, ValueType>`。
- 页数据通过 `reinterpret_cast<LeafPage *>(page->GetData())` / `reinterpret_cast<InternalPage *>(page->GetData())` 访问。

### 1.2 键与比较器

- 所有 key 按 `KeyComparator` 升序存放。
- `comparator(a, b) < 0` 表示 `a < b`；`== 0` 表示相等。
- 本项目只支持唯一键；重复 key 插入返回失败。
- 内部页 `array_[0].first` 永远无效，任何查找都从下标 1 开始比较；`array_[0].second` 是最左 child。

### 1.3 size / max_size / min_size

- `size_`：叶页是 entry 数；内部页是 child 数（= entry 数）。
- `max_size_`：容量，来自 `LEAF_PAGE_SIZE` / `INTERNAL_PAGE_SIZE`。
- 插入后 `size_` 达到 `max_size_` 就分裂；不要写到下标 `>= max_size_`。
- `GetMinSize()`：
  - 根页：1；
  - 叶页：`max_size_ / 2`；
  - 内部页：`(max_size_ + 1) / 2`。
- `size_ < GetMinSize()` 视为 underflow；根页的 underflow 由 `AdjustRoot()` 单独处理。

### 1.4 根页与 header page

- `root_page_id_ == INVALID_PAGE_ID` 表示空树。
- 第一次 `Insert` 创建根叶页后调用 `UpdateRootPageId(1)`，在 page 0 的 header page 中插入 `<index_name_, root_page_id_>`。
- 之后根发生变化调用 `UpdateRootPageId(0)` 更新记录。
- 测试会先 `bpm->NewPage(&page_id)` 创建 page 0；树代码不要重复创建 header page。

### 1.5 pin / unpin

- `BufferPoolManager::NewPage` 和 `FetchPage` 返回的页是 pinned 的。
- 每条路径必须恰好 `UnpinPage` 一次；父页下降后立刻 unpin，返回给调用方的叶页由调用方 unpin。
- 修改过的页 unpin 时 `is_dirty = true`；只读页传 `false`。
- 不要 unpin 一个还持有 latch 的页；顺序是“先放锁，再 unpin”（CP2）。

### 1.6 latch（仅 CP2）

- `Page::RLatch/WLatch/RUnlatch/WUnlatch`；头文件 `common/rwlatch.h`。
- CP1 完全不加锁；CP2 用 latch crabbing。
- `Transaction::AddIntoPageSet(Page *)` 记录待释放的页；`GetPageSet()` 遍历；`AddIntoDeletedPageSet(page_id_t)` 记录待删除页。
- 迭代器的叶扫描在本项目测试中不是并发的（并发测试先 join 再范围扫描），所以 M3 不需要实现叶扫描锁。

### 1.7 返回值约定

- 叶页 `Lookup`：lower_bound，返回 `[0, GetSize()]`。
- 内部页 `Lookup`：应下降的 child 下标，返回 `[0, GetSize()-1]`。
- 叶页 `Insert`：返回插入下标；重复返回 `-1`。
- 叶页 `RemoveAndDeleteRecord`：返回新 size；不存在返回 `-1`。
- `BPlusTree::Insert`：成功 `true`，重复 `false`。
- `BPlusTree::GetValue`：找到 `true` 并 `push_back` 一个 value；没找到 `false`，不修改 `result`。
- `BPlusTree::Remove`：无返回值；key 不存在时静默返回。

### 1.8 模板实例化

- `b_plus_tree_leaf_page.cpp`、`b_plus_tree_internal_page.cpp`、`b_plus_tree.cpp`、`index_iterator.cpp` 底部都有 `template class ...;` 显式实例化。
- 任何新增成员函数的定义必须放在这些 `template class ...;` 之前，否则链接会报 `undefined reference`。
- 新增 helper 只在头文件声明、没有定义时，调用方编译能过但链接失败。此时有两个选择：
  - 加 `throw std::runtime_error("TODO")` 占位，使整个项目可链接、可运行；
  - 不加占位，开发期只编译静态库（见 1.9）。

### 1.9 不加 throw 占位时的构建方式

- `bustub` 是 STATIC 库，`ar` 不解析未定义符号；只声明不定义时，`make bustub -j` 可以通过。
- 默认 `make` 会构建 `tools/b_plus_tree_printer` 并链接；任何被 `b_plus_tree.cpp.o` 引用但未定义的方法都会报 `undefined reference`。
- 因此不加 throw 时，三个开发分支统一用：

  ```bash
  cd src/build && make bustub -j$(nproc)
  ```

  不要运行 `make`、`make b_plus_tree_*_test` 或 `b_plus_tree_printer`，直到集成日所有定义齐全。
- 集成日再跑全量 `make` 和测试；如果某个方法忘了实现，链接器会在这一步报出来。
- 不加 throw 的代价是错误从“运行时 TODO”变成“链接时 undefined reference”，定位稍难；但省掉占位代码，适合“只在集成时统一测试”的流程。

---

## 2. M1：页面层（官方 Task 1）

### 2.1 负责文件

| 文件 | 动作 |
|---|---|
| `src/storage/page/b_plus_tree_page.cpp` | 实现基类 getter/setter |
| `src/include/storage/page/b_plus_tree_leaf_page.h` | 加声明 |
| `src/storage/page/b_plus_tree_leaf_page.cpp` | 实现叶页 |
| `src/include/storage/page/b_plus_tree_internal_page.h` | 加声明 |
| `src/storage/page/b_plus_tree_internal_page.cpp` | 实现内部页 |

### 2.2 需要实现的方法列表

#### `BPlusTreePage`（`b_plus_tree_page.cpp`）

- [ ] `IsLeafPage()`
- [ ] `IsRootPage()`
- [ ] `SetPageType(IndexPageType)`
- [ ] `GetSize()` / `SetSize(int)` / `IncreaseSize(int)`
- [ ] `GetMaxSize()` / `SetMaxSize(int)` / `GetMinSize()`
- [ ] `GetParentPageId()` / `SetParentPageId(page_id_t)`
- [ ] `GetPageId()` / `SetPageId(page_id_t)`
- [ ] `SetLSN(lsn_t)`（已有，确认即可）

#### `BPlusTreeLeafPage`（`b_plus_tree_leaf_page.cpp`）

- [ ] `Init(page_id_t, page_id_t, int)`
- [ ] `GetNextPageId()` / `SetNextPageId(page_id_t)`
- [ ] `KeyAt(int)`
- [ ] `GetItem(int)`
- [ ] `Lookup(const KeyType &, const KeyComparator &)`
- [ ] `Insert(const KeyType &, const ValueType &, const KeyComparator &)`
- [ ] `RemoveAndDeleteRecord(const KeyType &, const KeyComparator &)`
- [ ] `MoveHalfTo(BPlusTreeLeafPage *)`
- [ ] `MoveAllTo(BPlusTreeLeafPage *)`
- [ ] `MoveFirstToEndOf(BPlusTreeLeafPage *)`
- [ ] `MoveLastToBeginningOf(BPlusTreeLeafPage *)`

#### `BPlusTreeInternalPage`（`b_plus_tree_internal_page.cpp`）

- [ ] `Init(page_id_t, page_id_t, int)`
- [ ] `KeyAt(int)` / `SetKeyAt(int, const KeyType &)`
- [ ] `ValueAt(int)` / `SetValueAt(int, const ValueType &)`
- [ ] `Lookup(const KeyType &, const KeyComparator &)`
- [ ] `PopulateNewRoot(const ValueType &, const KeyType &, const ValueType &)`
- [ ] `InsertNodeAfter(const ValueType &, const ValueType &, const KeyType &)`
- [ ] `RemoveAt(int)`
- [ ] `MoveHalfTo(BPlusTreeInternalPage *, const KeyType &)`
- [ ] `MoveAllTo(BPlusTreeInternalPage *, const KeyType &)`
- [ ] `MoveFirstToEndOf(BPlusTreeInternalPage *, const KeyType &)`
- [ ] `MoveLastToBeginningOf(BPlusTreeInternalPage *, const KeyType &)`

### 2.3 对外声明（M2 / M3 依赖）

> 下面这些声明放在对应的 `.h` 里；注释就是契约。
> 页面层只负责“搬数据、改 size”，**父页分隔 key、parent_page_id_、叶页 next_page_id_ 一律由 M2 树层维护**。

#### 2.3.1 `BPlusTreePage`（已有声明，仅实现）

```cpp
class BPlusTreePage {
 public:
  /** @brief 是否叶页；只读 page_type_，不修改字段。 */
  auto IsLeafPage() const -> bool;

  /** @brief 是否根页；只读 parent_page_id_ == INVALID_PAGE_ID，不修改字段。 */
  auto IsRootPage() const -> bool;

  /** @brief 设置页类型；修改 page_type_。允许调用：无。 */
  void SetPageType(IndexPageType page_type);

  /** @brief 返回/设置 entry 数；SetSize 修改 size_，IncreaseSize 修改 size_ += amount。 */
  auto GetSize() const -> int;
  void SetSize(int size);
  void IncreaseSize(int amount);

  /** @brief 返回/设置容量；SetMaxSize 修改 max_size_。 */
  auto GetMaxSize() const -> int;
  void SetMaxSize(int max_size);

  /**
   * @brief 最小 size。
   * @return 根页 1；叶页 max_size_/2；内部页 (max_size_+1)/2。
   * @note 不修改字段。
   */
  auto GetMinSize() const -> int;

  /** @brief 父页 id；SetParentPageId 修改 parent_page_id_。 */
  auto GetParentPageId() const -> page_id_t;
  void SetParentPageId(page_id_t parent_page_id);

  /** @brief 本页 id；SetPageId 修改 page_id_。 */
  auto GetPageId() const -> page_id_t;
  void SetPageId(page_id_t page_id);

  /** @brief 设置 LSN；修改 lsn_。 */
  void SetLSN(lsn_t lsn = INVALID_LSN);
};
```

#### 2.3.2 `BPlusTreeLeafPage`

```cpp
INDEX_TEMPLATE_ARGUMENTS
class BPlusTreeLeafPage : public BPlusTreePage {
 public:
  /**
   * @brief 初始化新叶页。
   * @param page_id 本页 id。
   * @param parent_id 父页 id；根页传 INVALID_PAGE_ID。
   * @param max_size 最大 entry 数，默认 LEAF_PAGE_SIZE。
   * @return 无。
   * @note 修改：page_type_=LEAF_PAGE、size_=0、max_size_=max_size、
   *       parent_page_id_=parent_id、page_id_=page_id、
   *       next_page_id_=INVALID_PAGE_ID。
   * @note 允许调用：BPlusTreePage::SetPageType/SetSize/SetMaxSize/
   *       SetParentPageId/SetPageId；本类 SetNextPageId。
   */
  void Init(page_id_t page_id, page_id_t parent_id = INVALID_PAGE_ID, int max_size = LEAF_PAGE_SIZE);

  /** @brief 返回下一页 id；只读 next_page_id_，不修改字段。 */
  auto GetNextPageId() const -> page_id_t;

  /** @brief 设置下一页 id；修改 next_page_id_。 */
  void SetNextPageId(page_id_t next_page_id);

  /** @brief 返回下标 index 的 key；只读 array_[index].first；index < GetSize()。 */
  auto KeyAt(int index) const -> KeyType;

  /**
   * @brief 返回下标 index 的完整 (key, value) 引用。
   * @return const MappingType&；index 必须 < GetSize()。
   * @note 不修改字段；M3 的 operator* 依赖它。
   * @note 允许调用：无（直接读 array_）。
   */
  auto GetItem(int index) const -> const MappingType &;

  /**
   * @brief lower_bound：第一个 KeyAt(i) >= key 的下标。
   * @param key 目标键。
   * @param comparator 比较器；cmp(a,b)<0 表示 a<b，==0 表示相等。
   * @return [0, GetSize()]；GetSize() 表示全部 key < 目标。
   * @note 不修改字段；要求 array_[0..size) 已按 comparator 升序。
   * @note 允许调用：GetSize()、KeyAt(i)、comparator。
   */
  auto Lookup(const KeyType &key, const KeyComparator &comparator) const -> int;

  /**
   * @brief 在有序位置插入 (key, value)。
   * @return 插入下标；若 key 已存在返回 -1（不插入）。
   * @note 修改：array_ 中 [index, size) 右移一位、size_++。
   * @note 允许调用：Lookup、GetSize、SetSize/IncreaseSize、KeyAt。
   * @note 前置条件：GetSize() < GetMaxSize()。
   */
  auto Insert(const KeyType &key, const ValueType &value, const KeyComparator &comparator) -> int;

  /**
   * @brief 删除精确匹配 key 的 entry。
   * @return 删除后的 size；key 不存在返回 -1。
   * @note 修改：array_ 中 (index, size) 左移一位、size_--。
   * @note 允许调用：Lookup、GetSize、SetSize、KeyAt。
   */
  auto RemoveAndDeleteRecord(const KeyType &key, const KeyComparator &comparator) -> int;

  /**
   * @brief 分裂：把本页后一半 [size/2, size) 搬到 recipient。
   * @param recipient 空叶页，通常由 NewPage + Init 创建。
   * @return 无。
   * @note 修改：本页 array_/size_；recipient 的 array_/size_。
   *       不修改 parent_page_id_、next_page_id_；由 M2 设置。
   * @note 允许调用：GetSize、SetSize、GetItem、KeyAt。
   * @note 前置条件：recipient->GetSize() == 0；本页 size >= 2。
   */
  void MoveHalfTo(BPlusTreeLeafPage *recipient);

  /**
   * @brief 合并：把本页全部 entry 追加到 recipient 末尾。
   * @note 修改：本页 size_=0；recipient 的 array_/size_。
   *       不修改 parent/next；由 M2 处理删除与链接。
   * @note 允许调用：GetSize、SetSize、GetItem。
   * @note 前置条件：recipient->GetSize() + GetSize() <= recipient->GetMaxSize()。
   */
  void MoveAllTo(BPlusTreeLeafPage *recipient);

  /**
   * @brief 借位：把本页第一个 entry 移到 recipient 末尾。
   * @note 修改：本页 array_/size_--；recipient array_/size_++。
   *       父页分隔 key 由 M2 更新；不改 next_page_id_。
   * @note 允许调用：GetSize、SetSize、GetItem。
   * @note 前置条件：本页 size > 0。
   */
  void MoveFirstToEndOf(BPlusTreeLeafPage *recipient);

  /**
   * @brief 借位：把本页最后一个 entry 移到 recipient 开头。
   * @note 修改：本页 size_--；recipient array_ 右移、size_++。
   *       父页分隔 key 由 M2 更新；不改 next_page_id_。
   * @note 允许调用：GetSize、SetSize、GetItem。
   * @note 前置条件：本页 size > 0。
   */
  void MoveLastToBeginningOf(BPlusTreeLeafPage *recipient);

 private:
  page_id_t next_page_id_;
  MappingType array_[1];
};
```

#### 2.3.3 `BPlusTreeInternalPage`

```cpp
INDEX_TEMPLATE_ARGUMENTS
class BPlusTreeInternalPage : public BPlusTreePage {
 public:
  /**
   * @brief 初始化新内部页。
   * @param page_id 本页 id。
   * @param parent_id 父页 id；根页传 INVALID_PAGE_ID。
   * @param max_size 最大 child 数，默认 INTERNAL_PAGE_SIZE。
   * @return 无。
   * @note 修改：page_type_=INTERNAL_PAGE、size_=0、max_size_=max_size、
   *       parent_page_id_=parent_id、page_id_=page_id。
   * @note 允许调用：BPlusTreePage 的 setter。
   */
  void Init(page_id_t page_id, page_id_t parent_id = INVALID_PAGE_ID, int max_size = INTERNAL_PAGE_SIZE);

  /** @brief 返回下标 index 的 key；只读 array_[index].first；index < GetSize()。 */
  auto KeyAt(int index) const -> KeyType;

  /** @brief 设置下标 index 的 key；修改 array_[index].first；index < GetSize()。 */
  void SetKeyAt(int index, const KeyType &key);

  /** @brief 返回下标 index 的 child page id；只读 array_[index].second；index < GetSize()。 */
  auto ValueAt(int index) const -> ValueType;

  /** @brief 设置下标 index 的 child page id；修改 array_[index].second。 */
  void SetValueAt(int index, const ValueType &value);

  /**
   * @brief 返回应下降到的 child 下标：最大的 i 使 KeyAt(i) <= key。
   * @return [0, GetSize()-1]；KeyAt(0) 永远忽略；size==0 时返回 0（防御）。
   * @note 不修改字段；要求 key[1..size) 升序。
   * @note 允许调用：GetSize、KeyAt、comparator。
   */
  auto Lookup(const KeyType &key, const KeyComparator &comparator) const -> int;

  /**
   * @brief 初始化新根：两个 child，一个分隔 key。
   * @param old_value 左 child page id。
   * @param new_key 分隔 key（右 child 的最小 key）。
   * @param new_value 右 child page id。
   * @note 修改：array_[0].second=old_value、array_[0].first=KeyType{}（无效）、
   *       array_[1].first=new_key、array_[1].second=new_value、size_=2。
   * @note 调用前先 Init；不改 page_type_（Init 已设）。
   * @note 允许调用：SetValueAt、SetKeyAt、SetSize。
   */
  void PopulateNewRoot(const ValueType &old_value, const KeyType &new_key, const ValueType &new_value);

  /**
   * @brief 在 old_value 之后插入 (new_key, new_value)。
   * @return 新 entry 下标；old_value 不存在时返回 -1（调用方应 assert）。
   * @note 修改：array_ 中 (index+1, size) 右移、size_++。
   * @note 允许调用：GetSize、ValueAt、SetValueAt、SetKeyAt、SetSize/IncreaseSize。
   * @note 前置条件：GetSize() < GetMaxSize()。
   */
  auto InsertNodeAfter(const ValueType &old_value, const ValueType &new_value, const KeyType &new_key) -> int;

  /**
   * @brief 删除下标 index 的 entry。
   * @note 修改：array_ 中 (index, size) 左移、size_--；
   *       若 index==0，array_[0].first 置 KeyType{}（Lookup 不读它）。
   * @note 允许调用：GetSize、SetSize、SetKeyAt。
   * @note 前置条件：0 <= index < GetSize()。
   */
  void RemoveAt(int index);

  /**
   * @brief 分裂：把后一半 entry 搬到 recipient，middle_key 作为 recipient 的 key[0]。
   * @param recipient 空内部页。
   * @param middle_key 原页 array_[size/2] 的 key，由 M2 读取并传入；
   *                   它是提升到父页的分隔 key。
   * @note 修改：本页 size_=size/2；recipient 的 array_/size_；
   *       recipient->array_[0].first = middle_key。
   *       不改 parent_page_id_；由 M2 设置。
   * @note 允许调用：GetSize、SetSize、ValueAt、SetValueAt、SetKeyAt。
   * @note 前置条件：recipient empty；size >= 2。
   */
  void MoveHalfTo(BPlusTreeInternalPage *recipient, const KeyType &middle_key);

  /**
   * @brief 合并：把本页 entry 追加到 recipient，middle_key 作为第一段的 key。
   * @param middle_key 父页中分隔 recipient 与本页的 key，由 M2 传入。
   * @note 修改：recipient 追加 (middle_key, ValueAt(0))，再追加 1..size-1；
   *       本页 size_=0。不改 parent；M2 删除本页。
   * @note 允许调用：GetSize、SetSize、ValueAt、SetValueAt、SetKeyAt。
   */
  void MoveAllTo(BPlusTreeInternalPage *recipient, const KeyType &middle_key);

  /**
   * @brief 借位：把本页第一个 entry 移到 recipient 末尾。
   * @param middle_key 由 M2 决定并传入，作为被移动 entry 的 key；
   *                   页面层原样写入，不判断它的语义。
   * @note 修改：本页 array_/size_--；recipient array_/size_++。
   *       父页 key 由 M2 在调用前后更新。
   * @note 允许调用：GetSize、SetSize、ValueAt、SetValueAt、SetKeyAt。
   */
  void MoveFirstToEndOf(BPlusTreeInternalPage *recipient, const KeyType &middle_key);

  /**
   * @brief 借位：把本页最后一个 entry 移到 recipient 开头。
   * @param middle_key 由 M2 决定并传入，作为被移动 entry 的 key；
   *                   页面层原样写入，不判断它的语义。
   * @note 修改：本页 size_--；recipient array_ 右移、size_++。
   *       父页 key 由 M2 在调用前后更新。
   * @note 允许调用：GetSize、SetSize、ValueAt、SetValueAt、SetKeyAt。
   */
  void MoveLastToBeginningOf(BPlusTreeInternalPage *recipient, const KeyType &middle_key);

 private:
  MappingType array_[1];
};
```

### 2.4 M1 可以使用的其他文件方法

- `BPlusTreePage` 自己的 getter/setter。
- `KeyComparator` 的 `operator()`。
- `MappingType`（`std::pair<KeyType, ValueType>`）。
- 标准库：`<cstring>`、`<algorithm>`、`<utility>`、`assert`。
- **不能**使用 `BufferPoolManager`、`Page`、`BPlusTree`、`Transaction`；页面层不感知 buffer pool。

### 2.5 M1 自测

- 编译：`cd src/build && make bustub -j$(nproc)`（只编译静态库，不链接可执行文件）。
- 用 `b_plus_tree_printer` 手工构造小页，或写一个只 new 一个 page、Init、Insert、Lookup、Remove 的临时测试。
- 检查：`GetMinSize()` 三种页、`Insert` 返回 -1 的重复 key、`MoveHalfTo` 后两边 size 之和不变。

### 2.6 M1 边界

- 不改 `b_plus_tree.*`、`index_iterator.*`、测试文件。
- 不维护父页 key、`parent_page_id_`、`next_page_id_`（除了自己的 `Init`/`SetNextPageId`）。
- 不实现删除时的页面合并策略；只提供 `Move*` 原子操作。
- 新增函数定义放在 `.cpp` 底部 `template class ...;` 之前。

---

## 3. M2：树核心 + 并发（官方 Task 2 + Task 4）

### 3.1 负责文件

| 文件 | 动作 |
|---|---|
| `src/include/storage/index/b_plus_tree.h` | 加私有声明 |
| `src/storage/index/b_plus_tree.cpp` | 实现单线程树 + CP2 并发 |

### 3.2 需要实现的方法列表

#### 公共 API（已有声明，补实现）

- [ ] `IsEmpty()`
- [ ] `GetValue(key, result, transaction)`
- [ ] `Insert(key, value, transaction)`
- [ ] `Remove(key, transaction)`
- [ ] `Begin()`
- [ ] `Begin(key)`
- [ ] `End()`
- [ ] `GetRootPageId()`

#### 私有 helper（CP1）

- [ ] `UpdateRootPageId(int insert_record)`（已有骨架，确认逻辑）
- [ ] `FindLeafPage(key, op, transaction)`
- [ ] `FindLeftmostLeafPage()`
- [ ] `StartNewTree(key, value)`
- [ ] `InsertIntoLeaf(leaf, key, value)`
- [ ] `InsertIntoLeafAfterSplitting(leaf, key, value, transaction)`
- [ ] `InsertIntoParent(old_node, key, new_node, transaction)`
- [ ] `CoalesceOrRedistribute(node, transaction)`
- [ ] `Coalesce(neighbor, node, index, transaction)`
- [ ] `Redistribute(neighbor, node, index)`
- [ ] `AdjustRoot()`
- [ ] `GetIndex(parent, value)`

#### CP2 并发（同一文件，第二阶段）

- [ ] `Operation` 枚举 + `FindLeafPage` 的 latch crabbing
- [ ] `GetValue` 走 `Operation::Read`
- [ ] `Insert` / `Remove` 走 `Operation::Insert` / `Operation::Delete`
- [ ] `ReleaseLatchFromQueue(transaction)`
- [ ] `std::mutex root_latch_`（CP2 再加；CP1 加了会触发 unused-private-field）
- [ ] `Transaction` 的 `page_set_` / `deleted_page_set_` 使用

### 3.3 对外声明（M3 / M4 依赖）

> M2 依赖 M3 的 `IndexIterator` 构造签名；M3 的集成测试依赖 M2 的 `Begin/Begin(key)/End` 能跑通；M4 只通过公共 API 跑测试。
> 下面的私有 helper 是 M2 内部契约，冻结它是为了 CP1→CP2 不返工。

#### 3.3.1 公共 API（`b_plus_tree.h` 已有，补注释）

```cpp
  /**
   * @brief 树是否为空。
   * @return root_page_id_ == INVALID_PAGE_ID。
   * @note 不修改字段；不加锁（CP2 若需要可加 root latch）。
   */
  auto IsEmpty() const -> bool;

  /**
   * @brief 点查。
   * @param key 目标键。
   * @param result 输出；找到时 push_back 一个 value，不 clear。
   * @param transaction CP2 读路径使用；CP1 可为 nullptr。
   * @return true 表示找到；false 表示不存在，result 不变。
   * @note 修改：result；CP2 可能修改 transaction 的 page set（读路径通常不记录）。
   * @note 允许调用：M1 的 leaf Lookup/GetItem/KeyAt；FindLeafPage。
   */
  auto GetValue(const KeyType &key, std::vector<ValueType> *result,
                Transaction *transaction = nullptr) -> bool;

  /**
   * @brief 插入唯一键。
   * @param key/value 待插入键值。
   * @param transaction CP2 使用；CP1 可为 nullptr。
   * @return true 成功；false 表示 key 已存在。
   * @note 修改：root_page_id_（首次/分裂）、页内容、header page、CP2 的 page set。
   * @note 允许调用：FindLeafPage、StartNewTree、InsertIntoLeaf、
   *       InsertIntoLeafAfterSplitting、InsertIntoParent、UpdateRootPageId、
   *       M1 的 leaf Insert/Lookup。
   */
  auto Insert(const KeyType &key, const ValueType &value, Transaction *transaction = nullptr) -> bool;

  /**
   * @brief 删除 key；不存在时静默返回。
   * @param key 目标键。
   * @param transaction CP2 使用；CP1 可为 nullptr。
   * @note 修改：页内容、root_page_id_、header page、CP2 的 page set/deleted set。
   * @note 允许调用：FindLeafPage、M1 的 RemoveAndDeleteRecord、
   *       CoalesceOrRedistribute、AdjustRoot、UpdateRootPageId。
   */
  void Remove(const KeyType &key, Transaction *transaction = nullptr);

  /**
   * @brief 最左叶页的 begin 迭代器。
   * @return 空树返回 End()；否则返回持有 pinned 叶页的 iterator（index=0）。
   * @note 调用方不要手动 unpin；iterator 析构/++ 负责。
   * @note 允许调用：FindLeftmostLeafPage、M3 的 IndexIterator 构造。
   */
  auto Begin() -> INDEXITERATOR_TYPE;

  /**
   * @brief 第一个 key >= 给定 key 的迭代器。
   * @return 没有满足条件的 key 时返回 End()。
   * @note 若 Lookup 落到叶尾之后，M2 负责前进到下一页；
   *       传给 IndexIterator 时必须满足 0 <= index < leaf->GetSize()。
   * @note 允许调用：FindLeafPage、M1 leaf 的 Lookup/GetNextPageId、M3 构造。
   */
  auto Begin(const KeyType &key) -> INDEXITERATOR_TYPE;

  /**
   * @brief 结束哨兵。
   * @return 默认构造的 IndexIterator（page_ == nullptr）。
   * @note 不修改字段。
   */
  auto End() -> INDEXITERATOR_TYPE;

  /**
   * @brief 返回根页 id。
   * @return root_page_id_，可能为 INVALID_PAGE_ID。
   * @note 不修改字段。
   */
  auto GetRootPageId() -> page_id_t;
```

#### 3.3.2 私有 helper（`b_plus_tree.h` 新增）

```cpp
 private:
  enum class Operation { Read, Insert, Delete };

  // 已有
  void UpdateRootPageId(int insert_record = 0);

  /**
   * @brief 从根下降到包含 key 的叶页。
   * @param key 目标键。
   * @param op Read/Insert/Delete；CP1 忽略，CP2 决定加锁策略。
   * @param transaction CP2 用于记录待释放锁的页；CP1 可传 nullptr。
   * @return pinned 的叶页指针；调用方负责 UnpinPage。
   * @note CP1：只 Fetch/Unpin 路径上的内部页，不 latch。
   *       CP2：Read 用 RLatch，Insert/Delete 用 WLatch crabbing；
   *       Insert/Delete 返回时叶页仍在 transaction 的 page set 中，
   *       调用方必须调用 ReleaseLatchFromQueue 释放。
   * @note 修改：transaction 的 page set；不修改 root_page_id_。
   * @note 允许调用：buffer_pool_manager_->FetchPage、Page::GetData/GetPageId/
   *       RLatch/WLatch/RUnlatch/WUnlatch、InternalPage::Lookup/ValueAt、
   *       BPlusTreePage::IsLeafPage、Transaction::AddIntoPageSet。
   */
  auto FindLeafPage(const KeyType &key, Operation op = Operation::Read,
                    Transaction *transaction = nullptr) -> Page *;

  /**
   * @brief 从根走到最左叶页。
   * @return pinned 的叶页；空树返回 nullptr。
   * @note CP2 读路径使用 RLatch；调用方读完后 Unpin(false)。
   * @note 允许调用：FetchPage、InternalPage::ValueAt(0)、Page::GetData。
   */
  auto FindLeftmostLeafPage() -> Page *;

  /**
   * @brief 空树第一次 Insert：创建根叶页并写 header page。
   * @note 修改：root_page_id_、新页字段、header page。
   * @note 允许调用：NewPage、LeafPage::Init/Insert、UpdateRootPageId(1)、
   *       UnpinPage。
   */
  void StartNewTree(const KeyType &key, const ValueType &value);

  /**
   * @brief 把 (key, value) 插入叶页。
   * @return false 表示重复；true 表示插入成功。
   * @note 修改：leaf 的 array_/size_（通过 M1 的 Insert）。
   * @note 允许调用：leaf->Lookup、leaf->Insert、leaf->GetSize。
   */
  auto InsertIntoLeaf(LeafPage *leaf, const KeyType &key, const ValueType &value) -> bool;

  /**
   * @brief 叶页满时分裂并向上插分隔 key。
   * @param transaction CP2 传递 page set；CP1 可为 nullptr。
   * @note 修改：旧叶/新叶字段、next_page_id_、parent_page_id_、父页、根。
   * @note 允许调用：NewPage、LeafPage::Init/MoveHalfTo/Insert/SetNextPageId、
   *       InsertIntoParent、UnpinPage。
   */
  void InsertIntoLeafAfterSplitting(LeafPage *leaf, const KeyType &key, const ValueType &value,
                                    Transaction *transaction = nullptr);

  /**
   * @brief 把新 child 的分隔 key 插入父页；父页满则递归分裂。
   * @param old_node 已存在的 child。
   * @param key old_node 与 new_node 之间的分隔 key。
   * @param new_node 新 child。
   * @param transaction CP2 传递 page set；CP1 可为 nullptr。
   * @note 修改：父页 array_/size_、新根、root_page_id_、header page。
   * @note 允许调用：FetchPage、InternalPage::InsertNodeAfter/MoveHalfTo/
   *       PopulateNewRoot、UpdateRootPageId、UnpinPage、DeletePage。
   */
  void InsertIntoParent(BPlusTreePage *old_node, const KeyType &key, BPlusTreePage *new_node,
                        Transaction *transaction = nullptr);

  /**
   * @brief underflow 后选择借位或合并。
   * @param node 发生 underflow 的页。
   * @param transaction CP2 使用；CP1 可为 nullptr。
   * @note 修改：node、兄弟、父页、root_page_id_；可能删除页。
   * @note 允许调用：FetchPage、GetIndex、ValueAt、GetSize、GetMinSize、
   *       Redistribute、Coalesce、AdjustRoot、DeletePage、UnpinPage。
   */
  void CoalesceOrRedistribute(BPlusTreePage *node, Transaction *transaction = nullptr);

  /**
   * @brief 把 node 合并进 neighbor，并从父页删掉对应 entry。
   * @param neighbor 左或右兄弟。
   * @param node 被合并的页。
   * @param index node 在父页中的 child 下标。
   * @param transaction CP2 使用；CP1 可为 nullptr。
   * @note 修改：neighbor 的 array_/size_、父页 array_/size_、
   *       叶页 next_page_id_、root_page_id_；删除 node 页。
   * @note 允许调用：MoveAllTo、RemoveAt、SetNextPageId、DeletePage、
   *       UnpinPage、CoalesceOrRedistribute。
   */
  void Coalesce(BPlusTreePage *neighbor_node, BPlusTreePage *node, int index,
                Transaction *transaction = nullptr);

  /**
   * @brief 从兄弟借一个 entry 给 node，并更新父页分隔 key。
   * @param neighbor 左或右兄弟。
   * @param node 发生 underflow 的页。
   * @param index node 在父页中的 child 下标。
   * @note 修改：node/neighbor 的 array_/size_、父页 key。
   * @note 允许调用：MoveFirstToEndOf/MoveLastToBeginningOf、KeyAt、SetKeyAt、
   *       SetParentPageId。
   */
  void Redistribute(BPlusTreePage *neighbor_node, BPlusTreePage *node, int index);

  /**
   * @brief 处理根页：内部根只剩一个 child 时降为 child；
   *        叶根为空时置 root_page_id_=INVALID。
   * @note 修改：root_page_id_、header page；删除旧根页。
   * @note 允许调用：FetchPage、DeletePage、UnpinPage、UpdateRootPageId(0)。
   */
  void AdjustRoot();

  /**
   * @brief 在父页中查找 child 的下标。
   * @return i 使 parent->ValueAt(i) == value；找不到返回 -1。
   * @note 不修改字段。
   * @note 允许调用：InternalPage::ValueAt、GetSize。
   */
  auto GetIndex(BPlusTreePage *parent, const ValueType &value) -> int;
```

#### 3.3.3 CP2 额外私有成员（M2 自己加，不是跨模块契约）

```cpp
  /**
   * @brief 释放 transaction page set 中所有页的 latch 并 unpin。
   * @note 只能对 Insert/Delete 路径返回的页调用。
   * @note 顺序：先 WUnlatch，再 UnpinPage(page_id, true)。
   *       如果某页只读，不要放进 page set。
   */
  void ReleaseLatchFromQueue(Transaction *transaction);

  // CP2 根页锁；CP1 不要加，避免 -Wunused-private-field。
  std::mutex root_latch_;
```

### 3.4 M2 可以使用的其他文件方法

**M1 页面层：**

- `BPlusTreePage`：`IsLeafPage/IsRootPage/GetSize/SetSize/IncreaseSize/GetMaxSize/GetMinSize/GetParentPageId/SetParentPageId/GetPageId/SetPageId/SetPageType`。
- `BPlusTreeLeafPage`：`Init/GetNextPageId/SetNextPageId/KeyAt/GetItem/Lookup/Insert/RemoveAndDeleteRecord/MoveHalfTo/MoveAllTo/MoveFirstToEndOf/MoveLastToBeginningOf`。
- `BPlusTreeInternalPage`：`Init/KeyAt/SetKeyAt/ValueAt/SetValueAt/Lookup/PopulateNewRoot/InsertNodeAfter/RemoveAt/MoveHalfTo/MoveAllTo/MoveFirstToEndOf/MoveLastToBeginningOf`。
- 不要直接访问 `array_`；用上面的方法。

**P1 Buffer Pool：**

- `buffer_pool_manager_->NewPage(&page_id)` → `Page *`（pinned）。
- `buffer_pool_manager_->FetchPage(page_id)` → `Page *`（pinned）。
- `buffer_pool_manager_->UnpinPage(page_id, is_dirty)`。
- `buffer_pool_manager_->DeletePage(page_id)`（页必须已 unpin，且无人引用）。
- `Page::GetData/GetPageId/RLatch/WLatch/RUnlatch/WUnlatch`。

**Transaction（CP2）：**

- `AddIntoPageSet(Page *)`、`GetPageSet()`。
- `AddIntoDeletedPageSet(page_id_t)`、`GetDeletedPageSet()`。

**HeaderPage：**

- `InsertRecord(name, root_id)`、`UpdateRecord(name, root_id)`、`GetRootId(name, &root_id)`。

**M3 迭代器：**

- `INDEXITERATOR_TYPE(buffer_pool_manager_, page, index)`。
- `INDEXITERATOR_TYPE()` 作为 `End()`。

**其他：**

- `KeyComparator`、`RID`、`GenericKey`。

### 3.5 CP2 并发约定

1. `FindLeafPage` 的签名不变，CP1 忽略 `op/transaction`；CP2 在同一个函数里补 latch crabbing。
2. `GetValue` 用 `Operation::Read`；`Insert` 用 `Operation::Insert`；`Remove` 用 `Operation::Delete`。
3. Read 路径：父页 RLatch → Fetch child → 放父锁 → 继续；返回叶页时只 pin，不持锁；调用方读完 `Unpin(false)`。
4. Insert/Delete 路径：WLatch 根 → 下降；如果 child “安全”（不会 split/merge），释放祖先锁；否则把祖先页放进 `transaction` 的 page set。
5. 操作完成后统一 `ReleaseLatchFromQueue(transaction)`：先 WUnlatch，再 `UnpinPage(page_id, true)`。
6. 根页变化（新根、缩根、header page 更新）用 `std::mutex root_latch_` 保护；不要和页 latch 顺序搞反（先 root latch，再页 latch）。
7. 删除页的顺序：先从父页 RemoveAt，再 `UnpinPage(node, true)`，最后 `DeletePage(node_id)`；不要在还持有 latch 时 DeletePage。
8. 迭代器不做并发叶扫描；并发测试在 join 之后才范围扫描。

### 3.6 M2 自测

- `make b_plus_tree_insert_test` → `./test/b_plus_tree_insert_test`（C1 三个测试）。
- `make b_plus_tree_delete_test` → `./test/b_plus_tree_delete_test --gtest_also_run_disabled_tests`（默认是 DISABLED）。
- 调试：`make b_plus_tree_printer`，`5 5`、`f input.txt`、`g my-tree.dot`、`dot -Tpng -O my-tree.dot`。
- CP2：`make b_plus_tree_concurrent_test`、`make b_plus_tree_contention_test`。

### 3.7 M2 边界

- 不改 M1 的页文件、M3 的迭代器文件、测试文件。
- `Begin/Begin(key)/End` 必须调用 M3 的构造函数，不要自己实现迭代器逻辑。
- CP1 不要提前加 `root_latch_`，否则 `-Wall -Wextra -Werror` 会报 unused private field。
- 新增函数定义放在 `b_plus_tree.cpp` 底部 `template class BPlusTree<...>;` 之前。

---

## 4. M3：迭代器类（官方 Task 3）

### 4.1 负责文件

| 文件 | 动作 |
|---|---|
| `src/include/storage/index/index_iterator.h` | 声明构造函数、成员、operator |
| `src/storage/index/index_iterator.cpp` | 实现迭代器 |

### 4.2 需要实现的方法列表

- [ ] `IndexIterator()`：End 哨兵。
- [ ] `IndexIterator(BufferPoolManager *, Page *, int)`：接管 pin。
- [ ] `~IndexIterator()`：unpin 当前页。
- [ ] `IsEnd()`。
- [ ] `operator*()`。
- [ ] `operator++()`。
- [ ] `operator==()` / `operator!=()`。

### 4.3 对外声明（M2 依赖）

```cpp
INDEX_TEMPLATE_ARGUMENTS
class IndexIterator {
 public:
  /**
   * @brief 构造 End 哨兵。
   * @note 修改：bpm_=nullptr、page_=nullptr、index_=0。
   */
  IndexIterator();

  /**
   * @brief 构造指向某个叶页某个下标的迭代器。
   * @param bpm buffer pool，用于后续 FetchPage/UnpinPage；不能为空。
   * @param page 已 pinned 的叶页；迭代器接管这个 pin，调用方之后不要再 unpin。
   * @param index 叶页内下标；必须满足 0 <= index < leaf->GetSize()。
   * @note 修改：bpm_、page_、index_；不 Fetch/Unpin。
   * @note 允许调用：Page::GetData/GetPageId、LeafPage::GetSize（断言用）。
   * @note 前置条件：page != nullptr；page 的数据是 BPlusTreeLeafPage；index 合法。
   */
  IndexIterator(BufferPoolManager *bpm, Page *page, int index);

  /**
   * @brief 析构时释放当前页的 pin。
   * @note 若 page_ != nullptr，调用 bpm_->UnpinPage(page_->GetPageId(), false)。
   *       不持有 latch，所以不需要 Unlatch。
   */
  ~IndexIterator();

  /**
   * @brief 是否到 End。
   * @return page_ == nullptr。
   * @note 不修改字段。
   */
  auto IsEnd() -> bool;

  /**
   * @brief 解引用。
   * @return 当前叶页 GetItem(index_) 的 const 引用。
   * @note 不修改字段；前置条件 !IsEnd() 且 index_ < leaf->GetSize()。
   * @note 允许调用：Page::GetData、LeafPage::GetItem。
   */
  auto operator*() -> const MappingType &;

  /**
   * @brief 前进一格。
   * @return *this。
   * @note 若 index_+1 < 当前叶 size，只 ++index_。
   *       否则读 next_page_id：
   *       - INVALID_PAGE_ID：unpin 当前页，page_=nullptr，index_=0（变成 End）；
   *       - 否则：unpin 当前页，FetchPage(next)，index_=0。
   * @note 修改：index_、page_；可能修改 bpm_ 的 pin count。
   * @note 允许调用：Page::GetData/GetPageId、LeafPage::GetSize/GetNextPageId、
   *       BufferPoolManager::FetchPage/UnpinPage。
   * @note 前置条件：!IsEnd()；若已 End，直接返回 *this。
   */
  auto operator++() -> IndexIterator &;

  /**
   * @brief 相等：page_ 和 index_ 都相同。
   * @note End 与 End 相等；不修改字段。
   */
  auto operator==(const IndexIterator &itr) const -> bool;
  auto operator!=(const IndexIterator &itr) const -> bool;

 private:
  using LeafPage = BPlusTreeLeafPage<KeyType, ValueType, KeyComparator>;

  BufferPoolManager *bpm_{nullptr};
  Page *page_{nullptr};  // 迭代器持有这个 pin
  int index_{0};
};
```

### 4.4 M3 可以使用的其他文件方法

- M1 `BPlusTreeLeafPage`：`GetSize()`、`GetItem(int)`、`KeyAt(int)`、`GetNextPageId()`、`GetPageId()`（继承自 `BPlusTreePage`）。
- P1 `BufferPoolManager`：`FetchPage(page_id)`、`UnpinPage(page_id, false)`。
- P1 `Page`：`GetData()`、`GetPageId()`。
- `reinterpret_cast<LeafPage *>(page_->GetData())`。
- **不能**调用 `BPlusTree::Insert/Remove/GetValue`，也不要自己加叶扫描 latch。

### 4.5 M3 自测

- 独立测试：`NewPage` → `Init` → 手工 `Insert` 几个 key → `IndexIterator(bpm, page, 0)` → `++` / `*` / `IsEnd`。
- 集成测试：等 M2 的 `Begin/Begin(key)/End` 合入后，用 `b_plus_tree_concurrent_test` 的 `InsertTest1/2` 验证范围扫描。
- 检查：析构/++ 后 pin count 归零；跨叶时 `next_page_id` 正确；`End()` 与最后一个 `++` 相等。

### 4.6 M3 边界

- 不改 `b_plus_tree.cpp/h`；`Begin/Begin(key)/End` 由 M2 加。
- 不实现并发叶扫描锁；本项目并发测试先 join 再扫描。
- 新增函数定义放在 `index_iterator.cpp` 底部 `template class IndexIterator<...>;` 之前。
- 如果 CP2 确实要做并发叶扫描，由 M2 在 M3 完成后接手 `index_iterator.cpp`，M3 不再写；这是顺序交接，不是并行写。

---

## 5. M4：集成交付

### 5.1 负责文件

| 文件/目录 | 动作 |
|---|---|
| `p2_test.sh` | 修正测试目标与参数 |
| `result/` | 保存测试截图 |
| `_实验2/` 下的报告 | 撰写实验报告 |
| `.github/workflows/` | 如需 CI，可加 P2 目标 |

**不修改任何 `src/` 源码。**

### 5.2 任务清单

- [ ] 基线构建：`cd src/build && cmake .. && make -j$(nproc)`。
- [ ] 修正 `p2_test.sh`：去掉不存在的 `b_plus_tree_sequential_scale_test`；C1 用 `b_plus_tree_insert_test`；delete 加 `--gtest_also_run_disabled_tests`。
- [ ] 运行测试矩阵（见 5.3），记录结果与截图。
- [ ] 用 `b_plus_tree_printer` 在测试失败时输出 dot/png，辅助定位。
- [ ] `make format`、`make check-lint`、`make check-clang-tidy-p2`。
- [ ] 按 0.2 的顺序合并分支，解决冲突（只允许 M1/M2/M3 的 owner 改对应源码）。
- [ ] 汇总测试截图到 `result/`。
- [ ] 写报告：架构、页布局、插入/删除/迭代器/并发设计、测试结果、分工。
- [ ] 提交：`make submit-p2`（如果该 target 存在；否则按课程要求打包）。

### 5.3 测试矩阵

| 测试 | 命令 | 覆盖 |
|---|---|---|
| C1 插入 | `./test/b_plus_tree_insert_test` | InsertTest1/2、ScaleTestC1 |
| C1 删除 | `./test/b_plus_tree_delete_test --gtest_also_run_disabled_tests` | 删除、借位、合并、缩根 |
| CP2 并发 | `./test/b_plus_tree_concurrent_test` | 并发 Insert/Delete/Mix + 范围扫描 |
| 竞争 | `./test/b_plus_tree_contention_test` | 锁竞争基准 |
| 格式 | `make format` / `make check-lint` / `make check-clang-tidy-p2` | 代码规范 |

### 5.4 合并顺序

```text
p2/pages → p2/iterator → p2/tree → p2/integration
```

- 每合一个先 `make bustub -j` 编译；全部合完再 `make -j` 链接可执行文件。
- `p2/tree` 合入前，`p2/iterator` 必须已在 main，否则 `Begin` 链接失败。
- 冲突处理：`b_plus_tree.cpp` 只由 M2 改；`index_iterator.*` 只由 M3 改；页面文件只由 M1 改。

### 5.5 报告与提交

- 报告至少包含：页布局、`GetMinSize` 规则、插入分裂、删除借位/合并、迭代器、latch crabbing、测试截图、分工表。
- 截图命名与 P1 一致：`result_*.png`。
- 提交前确认：没有改测试期望、没有把 `build/` 提交、没有把个人临时文件提交。

### 5.6 M4 边界

- 不改源码；发现 bug 提给对应 owner。
- 如果时间紧必须由 M4 改源码，等对应 owner 的分支合并完成后再改，保证同一时刻只有一个写者。
- 不修改 `test/storage/*.cpp` 的期望值来“通过”。

---

## 6. 依赖、分支、合并

### 6.1 依赖图

```text
p2-contract（声明；占位可选）
   ├── M1 页面层 ──────────────┐
   ├── M3 迭代器类 ────────────┤
   ├── M2 树核心 + 并发 ───────┤ 依赖 M1 页 API + M3 构造
   └── M4 集成交付 ────────────┘ 只读全部
```

### 6.2 分支

| 分支 | owner | 允许改 |
|---|---|---|
| `p2/pages` | M1 | 页面 5 个文件 |
| `p2/tree` | M2 | `b_plus_tree.*` |
| `p2/iterator` | M3 | `index_iterator.*` |
| `p2/integration` | M4 | `p2_test.sh`、`result/`、报告 |

### 6.3 沟通规则

- 只有三种情况需要同步：
  1. contract commit 的签名评审（一次）；
  2. 某个 owner 确实要改已冻结的签名（改前通知依赖方）；
  3. 合并日的冲突处理。
- 其余时间不同步、不开会、不设中间验收；各自编译、各自自测。
- 任何跨文件修改都回到 owner，不直接改别人的文件。

---

## 7. 已知陷阱

1. `p2_test.sh` 引用了不存在的 `b_plus_tree_sequential_scale_test`；当前 C1 的 scale 测试在 `b_plus_tree_insert_test.cpp` 的 `BPlusTreeConcurrentTestC1.ScaleTestC1`。
2. `b_plus_tree_delete_test.cpp` 的两个测试是 `DISABLED_DeleteTest1/2`；默认运行 0 个测试，必须加 `--gtest_also_run_disabled_tests`。
3. `b_plus_tree_insert_test.cpp` 里的测试名叫 `BPlusTreeConcurrentTestC1`，实际是单线程 CP1 测试。
4. 所有新增模板成员函数的定义必须放在 `.cpp` 底部 `template class ...;` 之前。
5. CP1 不要加 `std::mutex root_latch_`；`-Wall -Wextra -Werror` + Clang 会报 unused private field。
6. 内部页 `key[0]` 永远无效；`Lookup` 从下标 1 开始比较。
7. `FindLeafPage` 返回的页是 pinned 的；每条路径都要恰好 unpin 一次。
8. 迭代器持有叶页的 pin；`Begin/Begin(key)` 返回后调用方不要手动 unpin。
9. 删除页的顺序：父页 `RemoveAt` → `UnpinPage(node, true)` → `DeletePage(node_id)`；不要在持锁时删除。
10. `make format` 会改文件；在提交前跑，避免把格式改动混进功能 commit。

---

## 8. 最终检查表

- [ ] `p2-contract` commit 包含 leaf/internal/b_plus_tree/index_iterator 的声明（`throw` 占位可选）。
- [ ] M1 的 `.h` 与本文档一致；M2/M3 只读。
- [ ] M2 的 `FindLeafPage` 签名与本文档一致；CP1 忽略 `op/transaction`。
- [ ] M3 的构造函数签名与本文档一致；M2 按此构造。
- [ ] 没有 M3 改 `b_plus_tree.cpp`，没有 M1 改树文件，没有 M4 改源码。
- [ ] 合并顺序 `pages → iterator → tree → integration`。
- [ ] 最终测试：insert、delete（含 disabled）、concurrent、contention 全绿。
- [ ] `make format`、`make check-lint`、`make check-clang-tidy-p2` 通过。
- [ ] `result/` 截图与报告完成。
