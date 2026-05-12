#include "onebase/storage/index/b_plus_tree.h"
#include "onebase/storage/index/b_plus_tree_iterator.h"
#include <functional>

namespace onebase {

namespace {

template <typename KeyType, typename ValueType, typename KeyComparator>
auto FindLeaf(BufferPoolManager *bpm, page_id_t root, const KeyType &key, bool left_most,
              const KeyComparator &cmp) -> page_id_t {
  page_id_t cur = root;
  while (true) {
    Page *pg = bpm->FetchPage(cur);
    auto *base = reinterpret_cast<BPlusTreePage *>(pg->GetData());
    if (base->IsLeafPage()) {
      bpm->UnpinPage(cur, false);
      return cur;
    }
    auto *intern = reinterpret_cast<BPlusTreeInternalPage<KeyType, page_id_t, KeyComparator> *>(pg->GetData());
    const page_id_t nxt = left_most ? intern->ValueAt(0) : intern->Lookup(key, cmp);
    bpm->UnpinPage(cur, false);
    cur = nxt;
  }
}

template <typename KeyType, typename ValueType, typename KeyComparator>
void SetPageParent(BufferPoolManager *bpm, page_id_t child, page_id_t parent) {
  Page *p = bpm->FetchPage(child);
  auto *t = reinterpret_cast<BPlusTreePage *>(p->GetData());
  t->SetParentPageId(parent);
  bpm->UnpinPage(child, true);
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto GetPageParent(BufferPoolManager *bpm, page_id_t child) -> page_id_t {
  Page *p = bpm->FetchPage(child);
  auto *t = reinterpret_cast<BPlusTreePage *>(p->GetData());
  const page_id_t par = t->GetParentPageId();
  bpm->UnpinPage(child, false);
  return par;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
void InsertIntoParent(BufferPoolManager *bpm, page_id_t *root_ptr, const KeyComparator &cmp, int internal_max,
                      page_id_t old_node_id, const KeyType &key, page_id_t new_node_id) {
  if (old_node_id == *root_ptr) {
    page_id_t new_root_id = INVALID_PAGE_ID;
    Page *root_pg = bpm->NewPage(&new_root_id);
    auto *root = reinterpret_cast<BPlusTreeInternalPage<KeyType, page_id_t, KeyComparator> *>(root_pg->GetData());
    root->Init(internal_max);
    root->PopulateNewRoot(old_node_id, key, new_node_id);
    SetPageParent<KeyType, ValueType, KeyComparator>(bpm, old_node_id, new_root_id);
    SetPageParent<KeyType, ValueType, KeyComparator>(bpm, new_node_id, new_root_id);
    *root_ptr = new_root_id;
    bpm->UnpinPage(new_root_id, true);
    return;
  }

  const page_id_t parent_id = GetPageParent<KeyType, ValueType, KeyComparator>(bpm, old_node_id);
  Page *pp = bpm->FetchPage(parent_id);
  auto *parent = reinterpret_cast<BPlusTreeInternalPage<KeyType, page_id_t, KeyComparator> *>(pp->GetData());
  parent->InsertNodeAfter(old_node_id, key, new_node_id);
  SetPageParent<KeyType, ValueType, KeyComparator>(bpm, new_node_id, parent_id);

  if (parent->GetSize() > parent->GetMaxSize()) {
    page_id_t new_int_id = INVALID_PAGE_ID;
    Page *np = bpm->NewPage(&new_int_id);
    auto *new_int = reinterpret_cast<BPlusTreeInternalPage<KeyType, page_id_t, KeyComparator> *>(np->GetData());
    new_int->Init(internal_max);
    const int split = (parent->GetSize() + 1) / 2;
    const KeyType up_key = parent->KeyAt(split);
    parent->MoveHalfTo(new_int, up_key);
    for (int i = 0; i < new_int->GetSize(); ++i) {
      SetPageParent<KeyType, ValueType, KeyComparator>(bpm, new_int->ValueAt(i), new_int_id);
    }
    bpm->UnpinPage(new_int_id, true);
    bpm->UnpinPage(parent_id, true);
    InsertIntoParent<KeyType, ValueType, KeyComparator>(bpm, root_ptr, cmp, internal_max, parent_id, up_key,
                                                         new_int_id);
    return;
  }
  bpm->UnpinPage(parent_id, true);
}

template <typename KeyType, typename ValueType, typename KeyComparator>
void AdjustRoot(BufferPoolManager *bpm, page_id_t *root_ptr) {
  if (*root_ptr == INVALID_PAGE_ID) {
    return;
  }
  Page *p = bpm->FetchPage(*root_ptr);
  auto *t = reinterpret_cast<BPlusTreePage *>(p->GetData());
  if (t->IsLeafPage() && t->GetSize() == 0) {
    bpm->UnpinPage(*root_ptr, false);
    bpm->DeletePage(*root_ptr);
    *root_ptr = INVALID_PAGE_ID;
    return;
  }
  if (!t->IsLeafPage() && t->GetSize() == 1) {
    auto *intern = reinterpret_cast<BPlusTreeInternalPage<KeyType, page_id_t, KeyComparator> *>(p->GetData());
    const page_id_t new_root = intern->RemoveAndReturnOnlyChild();
    bpm->UnpinPage(*root_ptr, true);
    bpm->DeletePage(*root_ptr);
    *root_ptr = new_root;
    SetPageParent<KeyType, ValueType, KeyComparator>(bpm, new_root, INVALID_PAGE_ID);
    return;
  }
  bpm->UnpinPage(*root_ptr, false);
}

template <typename KeyType, typename ValueType, typename KeyComparator>
void CoalesceOrRedistribute(BufferPoolManager *bpm, page_id_t *root_ptr, const KeyComparator &cmp, int internal_max,
                           page_id_t node_id) {
  Page *np = bpm->FetchPage(node_id);
  auto *node = reinterpret_cast<BPlusTreePage *>(np->GetData());

  if (node->GetSize() >= node->GetMinSize()) {
    bpm->UnpinPage(node_id, false);
    return;
  }
  if (node_id == *root_ptr) {
    bpm->UnpinPage(node_id, true);
    AdjustRoot<KeyType, ValueType, KeyComparator>(bpm, root_ptr);
    return;
  }

  const page_id_t parent_id = GetPageParent<KeyType, ValueType, KeyComparator>(bpm, node_id);
  Page *pp = bpm->FetchPage(parent_id);
  auto *parent = reinterpret_cast<BPlusTreeInternalPage<KeyType, page_id_t, KeyComparator> *>(pp->GetData());
  const int idx = parent->ValueIndex(node_id);
  if (idx < 0) {
    bpm->UnpinPage(parent_id, false);
    bpm->UnpinPage(node_id, false);
    return;
  }

  if (node->IsLeafPage()) {
    auto *leaf = reinterpret_cast<BPlusTreeLeafPage<KeyType, ValueType, KeyComparator> *>(np->GetData());

    if (idx > 0) {
      const page_id_t left_id = parent->ValueAt(idx - 1);
      Page *lp = bpm->FetchPage(left_id);
      auto *left = reinterpret_cast<BPlusTreeLeafPage<KeyType, ValueType, KeyComparator> *>(lp->GetData());
      if (left->GetSize() > left->GetMinSize()) {
        left->MoveLastToFrontOf(leaf);
        parent->SetKeyAt(idx, leaf->KeyAt(0));
        bpm->UnpinPage(left_id, true);
        bpm->UnpinPage(parent_id, true);
        bpm->UnpinPage(node_id, true);
        return;
      }
    }

    if (idx + 1 < parent->GetSize()) {
      const page_id_t right_id = parent->ValueAt(idx + 1);
      Page *rp = bpm->FetchPage(right_id);
      auto *right = reinterpret_cast<BPlusTreeLeafPage<KeyType, ValueType, KeyComparator> *>(rp->GetData());
      if (right->GetSize() > right->GetMinSize()) {
        right->MoveFirstToEndOf(leaf);
        parent->SetKeyAt(idx + 1, right->KeyAt(0));
        bpm->UnpinPage(right_id, true);
        bpm->UnpinPage(parent_id, true);
        bpm->UnpinPage(node_id, true);
        return;
      }
    }

    if (idx > 0) {
      const page_id_t left_id = parent->ValueAt(idx - 1);
      Page *lp = bpm->FetchPage(left_id);
      auto *left = reinterpret_cast<BPlusTreeLeafPage<KeyType, ValueType, KeyComparator> *>(lp->GetData());
      leaf->MoveAllTo(left);
      left->SetNextPageId(leaf->GetNextPageId());
      parent->Remove(idx);
      bpm->UnpinPage(left_id, true);
      bpm->UnpinPage(parent_id, true);
      bpm->UnpinPage(node_id, true);
      bpm->DeletePage(node_id);
      CoalesceOrRedistribute<KeyType, ValueType, KeyComparator>(bpm, root_ptr, cmp, internal_max, parent_id);
      return;
    }

    const page_id_t right_id = parent->ValueAt(idx + 1);
    Page *rp = bpm->FetchPage(right_id);
    auto *right = reinterpret_cast<BPlusTreeLeafPage<KeyType, ValueType, KeyComparator> *>(rp->GetData());
    right->MoveAllTo(leaf);
    leaf->SetNextPageId(right->GetNextPageId());
    parent->Remove(idx + 1);
    bpm->UnpinPage(right_id, true);
    bpm->UnpinPage(parent_id, true);
    bpm->UnpinPage(node_id, true);
    bpm->DeletePage(right_id);
    CoalesceOrRedistribute<KeyType, ValueType, KeyComparator>(bpm, root_ptr, cmp, internal_max, parent_id);
    return;
  }

  auto *intern = reinterpret_cast<BPlusTreeInternalPage<KeyType, page_id_t, KeyComparator> *>(np->GetData());

  if (idx > 0) {
    const page_id_t left_id = parent->ValueAt(idx - 1);
    Page *lp = bpm->FetchPage(left_id);
    auto *left = reinterpret_cast<BPlusTreeInternalPage<KeyType, page_id_t, KeyComparator> *>(lp->GetData());
    if (left->GetSize() > left->GetMinSize()) {
      const KeyType mid = parent->KeyAt(idx);
      left->MoveLastToFrontOf(intern, mid);
      parent->SetKeyAt(idx, intern->KeyAt(1));
      SetPageParent<KeyType, ValueType, KeyComparator>(bpm, intern->ValueAt(0), node_id);
      bpm->UnpinPage(left_id, true);
      bpm->UnpinPage(parent_id, true);
      bpm->UnpinPage(node_id, true);
      return;
    }
  }

  if (idx + 1 < parent->GetSize()) {
    const page_id_t right_id = parent->ValueAt(idx + 1);
    Page *rp = bpm->FetchPage(right_id);
    auto *right = reinterpret_cast<BPlusTreeInternalPage<KeyType, page_id_t, KeyComparator> *>(rp->GetData());
    if (right->GetSize() > right->GetMinSize()) {
      const KeyType mid = parent->KeyAt(idx + 1);
      right->MoveFirstToEndOf(intern, mid);
      if (right->GetSize() > 1) {
        parent->SetKeyAt(idx + 1, right->KeyAt(1));
      } else {
        parent->SetKeyAt(idx + 1, mid);
      }
      SetPageParent<KeyType, ValueType, KeyComparator>(bpm, intern->ValueAt(intern->GetSize() - 1), node_id);
      bpm->UnpinPage(right_id, true);
      bpm->UnpinPage(parent_id, true);
      bpm->UnpinPage(node_id, true);
      return;
    }
  }

  if (idx > 0) {
    const page_id_t left_id = parent->ValueAt(idx - 1);
    Page *lp = bpm->FetchPage(left_id);
    auto *left = reinterpret_cast<BPlusTreeInternalPage<KeyType, page_id_t, KeyComparator> *>(lp->GetData());
    const KeyType mid = parent->KeyAt(idx);
    intern->MoveAllTo(left, mid);
    for (int i = 0; i < left->GetSize(); ++i) {
      SetPageParent<KeyType, ValueType, KeyComparator>(bpm, left->ValueAt(i), left_id);
    }
    parent->Remove(idx);
    bpm->UnpinPage(left_id, true);
    bpm->UnpinPage(parent_id, true);
    bpm->UnpinPage(node_id, true);
    bpm->DeletePage(node_id);
    CoalesceOrRedistribute<KeyType, ValueType, KeyComparator>(bpm, root_ptr, cmp, internal_max, parent_id);
    return;
  }

  const page_id_t right_id = parent->ValueAt(idx + 1);
  Page *rp = bpm->FetchPage(right_id);
  auto *right = reinterpret_cast<BPlusTreeInternalPage<KeyType, page_id_t, KeyComparator> *>(rp->GetData());
  const KeyType mid = parent->KeyAt(idx + 1);
  right->MoveAllTo(intern, mid);
  for (int i = 0; i < intern->GetSize(); ++i) {
    SetPageParent<KeyType, ValueType, KeyComparator>(bpm, intern->ValueAt(i), node_id);
  }
  parent->Remove(idx + 1);
  bpm->UnpinPage(right_id, true);
  bpm->UnpinPage(parent_id, true);
  bpm->UnpinPage(node_id, true);
  bpm->DeletePage(right_id);
  CoalesceOrRedistribute<KeyType, ValueType, KeyComparator>(bpm, root_ptr, cmp, internal_max, parent_id);
}

}  // namespace

template class BPlusTree<int, RID, std::less<int>>;

template <typename KeyType, typename ValueType, typename KeyComparator>
BPLUSTREE_TYPE::BPlusTree(std::string name, BufferPoolManager *bpm, const KeyComparator &comparator,
                           int leaf_max_size, int internal_max_size)
    : Index(std::move(name)), bpm_(bpm), comparator_(comparator),
      leaf_max_size_(leaf_max_size), internal_max_size_(internal_max_size) {
  if (leaf_max_size_ == 0) {
    leaf_max_size_ = static_cast<int>(
        (ONEBASE_PAGE_SIZE - sizeof(BPlusTreePage) - sizeof(page_id_t)) /
        (sizeof(KeyType) + sizeof(ValueType)));
  }
  if (internal_max_size_ == 0) {
    internal_max_size_ = static_cast<int>(
        (ONEBASE_PAGE_SIZE - sizeof(BPlusTreePage)) /
        (sizeof(KeyType) + sizeof(page_id_t)));
  }
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto BPLUSTREE_TYPE::IsEmpty() const -> bool {
  return root_page_id_ == INVALID_PAGE_ID;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto BPLUSTREE_TYPE::Insert(const KeyType &key, const ValueType &value) -> bool {
  if (IsEmpty()) {
    page_id_t root_id = INVALID_PAGE_ID;
    Page *pg = bpm_->NewPage(&root_id);
    auto *leaf = reinterpret_cast<BPlusTreeLeafPage<KeyType, ValueType, KeyComparator> *>(pg->GetData());
    leaf->Init(leaf_max_size_);
    leaf->Insert(key, value, comparator_);
    root_page_id_ = root_id;
    bpm_->UnpinPage(root_id, true);
    return true;
  }

  const page_id_t leaf_id =
      FindLeaf<KeyType, ValueType, KeyComparator>(bpm_, root_page_id_, key, false, comparator_);
  Page *pg = bpm_->FetchPage(leaf_id);
  auto *leaf = reinterpret_cast<BPlusTreeLeafPage<KeyType, ValueType, KeyComparator> *>(pg->GetData());

  ValueType tmp{};
  if (leaf->Lookup(key, &tmp, comparator_)) {
    bpm_->UnpinPage(leaf_id, false);
    return false;
  }

  const int sz_after = leaf->Insert(key, value, comparator_);
  if (sz_after <= leaf->GetMaxSize()) {
    bpm_->UnpinPage(leaf_id, true);
    return true;
  }

  page_id_t new_leaf_id = INVALID_PAGE_ID;
  Page *npg = bpm_->NewPage(&new_leaf_id);
  auto *new_leaf = reinterpret_cast<BPlusTreeLeafPage<KeyType, ValueType, KeyComparator> *>(npg->GetData());
  new_leaf->Init(leaf_max_size_);
  new_leaf->SetParentPageId(leaf->GetParentPageId());

  leaf->MoveHalfTo(new_leaf);
  new_leaf->SetNextPageId(leaf->GetNextPageId());
  leaf->SetNextPageId(new_leaf_id);

  const KeyType new_key = new_leaf->KeyAt(0);

  bpm_->UnpinPage(new_leaf_id, true);
  bpm_->UnpinPage(leaf_id, true);

  InsertIntoParent<KeyType, ValueType, KeyComparator>(bpm_, &root_page_id_, comparator_, internal_max_size_, leaf_id,
                                                      new_key, new_leaf_id);
  return true;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
void BPLUSTREE_TYPE::Remove(const KeyType &key) {
  if (IsEmpty()) {
    return;
  }
  const page_id_t leaf_id =
      FindLeaf<KeyType, ValueType, KeyComparator>(bpm_, root_page_id_, key, false, comparator_);
  Page *pg = bpm_->FetchPage(leaf_id);
  auto *leaf = reinterpret_cast<BPlusTreeLeafPage<KeyType, ValueType, KeyComparator> *>(pg->GetData());
  const int before = leaf->GetSize();
  const int after = leaf->RemoveAndDeleteRecord(key, comparator_);
  if (after == before) {
    bpm_->UnpinPage(leaf_id, false);
    return;
  }
  bpm_->UnpinPage(leaf_id, true);
  CoalesceOrRedistribute<KeyType, ValueType, KeyComparator>(bpm_, &root_page_id_, comparator_, internal_max_size_,
                                                             leaf_id);
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto BPLUSTREE_TYPE::GetValue(const KeyType &key, std::vector<ValueType> *result) -> bool {
  result->clear();
  if (IsEmpty()) {
    return false;
  }
  const page_id_t leaf_id =
      FindLeaf<KeyType, ValueType, KeyComparator>(bpm_, root_page_id_, key, false, comparator_);
  Page *pg = bpm_->FetchPage(leaf_id);
  auto *leaf = reinterpret_cast<BPlusTreeLeafPage<KeyType, ValueType, KeyComparator> *>(pg->GetData());
  ValueType v{};
  const bool ok = leaf->Lookup(key, &v, comparator_);
  bpm_->UnpinPage(leaf_id, false);
  if (ok) {
    result->push_back(v);
  }
  return ok;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto BPLUSTREE_TYPE::Begin() -> Iterator {
  if (IsEmpty()) {
    return End();
  }
  page_id_t pid =
      FindLeaf<KeyType, ValueType, KeyComparator>(bpm_, root_page_id_, KeyType{}, true, comparator_);
  while (pid != INVALID_PAGE_ID) {
    Page *pg = bpm_->FetchPage(pid);
    if (pg == nullptr) {
      return End();
    }
    auto *leaf = reinterpret_cast<BPlusTreeLeafPage<KeyType, ValueType, KeyComparator> *>(pg->GetData());
    if (leaf->GetSize() > 0) {
      Iterator it(pid, 0, bpm_);
      bpm_->UnpinPage(pid, false);
      return it;
    }
    const page_id_t nx = leaf->GetNextPageId();
    bpm_->UnpinPage(pid, false);
    pid = nx;
  }
  return End();
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto BPLUSTREE_TYPE::Begin(const KeyType &key) -> Iterator {
  if (IsEmpty()) {
    return End();
  }
  page_id_t pid = FindLeaf<KeyType, ValueType, KeyComparator>(bpm_, root_page_id_, key, false, comparator_);
  while (pid != INVALID_PAGE_ID) {
    Page *pg = bpm_->FetchPage(pid);
    auto *leaf = reinterpret_cast<BPlusTreeLeafPage<KeyType, ValueType, KeyComparator> *>(pg->GetData());
    const int idx = leaf->KeyIndex(key, comparator_);
    if (idx < leaf->GetSize()) {
      Iterator it(pid, idx, bpm_);
      bpm_->UnpinPage(pid, false);
      return it;
    }
    const page_id_t nx = leaf->GetNextPageId();
    bpm_->UnpinPage(pid, false);
    pid = nx;
  }
  return End();
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto BPLUSTREE_TYPE::End() -> Iterator {
  return Iterator(INVALID_PAGE_ID, 0, bpm_);
}

}  // namespace onebase
