#include "onebase/storage/page/b_plus_tree_leaf_page.h"
#include <functional>
#include "onebase/common/exception.h"

namespace onebase {

template class BPlusTreeLeafPage<int, RID, std::less<int>>;

template <typename KeyType, typename ValueType, typename KeyComparator>
void B_PLUS_TREE_LEAF_PAGE_TYPE::Init(int max_size) {
  SetPageType(IndexPageType::LEAF_PAGE);
  SetMaxSize(max_size);
  SetSize(0);
  next_page_id_ = INVALID_PAGE_ID;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto B_PLUS_TREE_LEAF_PAGE_TYPE::KeyAt(int index) const -> KeyType {
  return array_[index].first;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto B_PLUS_TREE_LEAF_PAGE_TYPE::ValueAt(int index) const -> ValueType {
  return array_[index].second;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto B_PLUS_TREE_LEAF_PAGE_TYPE::KeyIndex(const KeyType &key, const KeyComparator &comparator) const -> int {
  // 二分查找返回第一个 >= key 的位置
  int low = 0;
  int high = GetSize() - 1;
  while (low <= high) {
    int mid = low + (high - low) / 2;
    if (comparator(KeyAt(mid), key)) {  // KeyAt(mid) < key
      low = mid + 1;
    } else {
      high = mid - 1;
    }
  }
  return low;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto B_PLUS_TREE_LEAF_PAGE_TYPE::Lookup(const KeyType &key, ValueType *value,
                                         const KeyComparator &comparator) const -> bool {
  int idx = KeyIndex(key, comparator);
  if (idx >= GetSize() || comparator(key, KeyAt(idx)) || comparator(KeyAt(idx), key)) {
    return false;
  }
  *value = ValueAt(idx);
  return true;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto B_PLUS_TREE_LEAF_PAGE_TYPE::Insert(const KeyType &key, const ValueType &value,
                                         const KeyComparator &comparator) -> int {
  int idx = KeyIndex(key, comparator);
  int n = GetSize();

  // 如果 key 已存在（重复键），根据实验要求这里不插入（上层会处理）
  if (idx < n && !comparator(key, KeyAt(idx)) && !comparator(KeyAt(idx), key)) {
    return n;  // 不插入重复键
  }

  // 右移元素给新 key 腾位置
  for (int i = n; i > idx; --i) {
    array_[i] = array_[i - 1];
  }

  array_[idx].first = key;
  array_[idx].second = value;
  IncreaseSize(1);

  return GetSize();
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto B_PLUS_TREE_LEAF_PAGE_TYPE::RemoveAndDeleteRecord(const KeyType &key,
                                                        const KeyComparator &comparator) -> int {
  int idx = KeyIndex(key, comparator);
  if (idx >= GetSize() || comparator(key, KeyAt(idx)) || comparator(KeyAt(idx), key)) {
    return GetSize();  // key 不存在
  }

  // 左移覆盖被删除元素
  for (int i = idx + 1; i < GetSize(); ++i) {
    array_[i - 1] = array_[i];
  }
  IncreaseSize(-1);
  return GetSize();
}

template <typename KeyType, typename ValueType, typename KeyComparator>
void B_PLUS_TREE_LEAF_PAGE_TYPE::MoveHalfTo(BPlusTreeLeafPage *recipient) {
  int total = GetSize();
  int split = total / 2;                    // 叶子节点通常这样分割
  int nmove = total - split;
  int base = recipient->GetSize();

  for (int i = 0; i < nmove; ++i) {
    recipient->array_[base + i] = array_[split + i];
  }

  recipient->SetSize(base + nmove);
  SetSize(split);
}

template <typename KeyType, typename ValueType, typename KeyComparator>
void B_PLUS_TREE_LEAF_PAGE_TYPE::MoveAllTo(BPlusTreeLeafPage *recipient) {
  int base = recipient->GetSize();
  int n = GetSize();

  for (int i = 0; i < n; ++i) {
    recipient->array_[base + i] = array_[i];
  }

  recipient->SetSize(base + n);
  SetSize(0);
}

template <typename KeyType, typename ValueType, typename KeyComparator>
void B_PLUS_TREE_LEAF_PAGE_TYPE::MoveFirstToEndOf(BPlusTreeLeafPage *recipient) {
  if (GetSize() == 0) {
    return;
  }

  int r = recipient->GetSize();
  recipient->array_[r] = array_[0];
  recipient->IncreaseSize(1);

  // 左移
  for (int i = 1; i < GetSize(); ++i) {
    array_[i - 1] = array_[i];
  }
  IncreaseSize(-1);
}

template <typename KeyType, typename ValueType, typename KeyComparator>
void B_PLUS_TREE_LEAF_PAGE_TYPE::MoveLastToFrontOf(BPlusTreeLeafPage *recipient) {
  if (GetSize() == 0) {
    return;
  }

  int last = GetSize() - 1;
  auto kv = array_[last];
  IncreaseSize(-1);

  int rsz = recipient->GetSize();
  recipient->IncreaseSize(1);

  // 右移 recipient 的元素
  for (int i = recipient->GetSize() - 1; i >= 1; --i) {
    recipient->array_[i] = recipient->array_[i - 1];
  }
  recipient->array_[0] = kv;
}

}  // namespace onebase