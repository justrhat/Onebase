#include "onebase/storage/page/b_plus_tree_internal_page.h"
#include <functional>
#include "onebase/common/exception.h"

namespace onebase {

template class BPlusTreeInternalPage<int, page_id_t, std::less<int>>;

template <typename KeyType, typename ValueType, typename KeyComparator>
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::Init(int max_size) {
  SetPageType(IndexPageType::INTERNAL_PAGE);
  SetMaxSize(max_size);
  SetSize(0);
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::KeyAt(int index) const -> KeyType {
  return array_[index].first;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::SetKeyAt(int index, const KeyType &key) {
  array_[index].first = key;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::ValueAt(int index) const -> ValueType {
  return array_[index].second;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::SetValueAt(int index, const ValueType &value) {
  array_[index].second = value;
}

// ====================== 核心方法 ======================

template <typename KeyType, typename ValueType, typename KeyComparator>
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::ValueIndex(const ValueType &value) const -> int {
  for (int i = 0; i < GetSize(); ++i) {
    if (ValueAt(i) == value) {
      return i;
    }
  }
  return -1;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::Lookup(const KeyType &key, const KeyComparator &comparator) const -> ValueType {
  // 内部节点 key[0] 无效，从 index=1 开始查找
  int size = GetSize();
  if (size == 0) {
    // 理论上不会发生
    return ValueAt(0);
  }
  if (size == 1) {
    return ValueAt(0);
  }

  int low = 1, high = size - 1;
  while (low <= high) {
    int mid = (low + high) / 2;
    if (comparator(key, KeyAt(mid))) {
      high = mid - 1;
    } else {
      low = mid + 1;
    }
  }
  return ValueAt(low - 1);  // 返回最后一个 <= key 的 child
}

template <typename KeyType, typename ValueType, typename KeyComparator>
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::PopulateNewRoot(const ValueType &old_value,
                                                      const KeyType &key,
                                                      const ValueType &new_value) {
  SetValueAt(0, old_value);
  SetKeyAt(1, key);
  SetValueAt(1, new_value);
  SetSize(2);
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::InsertNodeAfter(const ValueType &old_value,
                                                      const KeyType &key,
                                                      const ValueType &new_value) -> int {
  int index = ValueIndex(old_value);
  if (index == -1) {
    return GetSize();  // 错误情况
  }

  IncreaseSize(1);
  int size = GetSize();

  // 向后移动元素
  for (int i = size - 1; i > index + 1; --i) {
    SetKeyAt(i, KeyAt(i - 1));
    SetValueAt(i, ValueAt(i - 1));
  }

  SetKeyAt(index + 1, key);
  SetValueAt(index + 1, new_value);

  return size;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::Remove(int index) {
  if (index < 0 || index >= GetSize()) {
    return;
  }

  // index == 0 时需要特殊处理（key[0] 无效）
  if (index == 0) {
    if (GetSize() >= 2) {
      SetValueAt(0, ValueAt(1));  // 把原来的第一个 child 保留
    }
    index = 1;  // 后续从 1 开始移动
  }

  // 向前移动元素
  for (int i = index; i < GetSize() - 1; ++i) {
    SetKeyAt(i, KeyAt(i + 1));
    SetValueAt(i, ValueAt(i + 1));
  }

  IncreaseSize(-1);
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::RemoveAndReturnOnlyChild() -> ValueType {
  ValueType only_child = ValueAt(0);
  SetSize(0);
  return only_child;
}

// ====================== 分裂与合并辅助 ======================

template <typename KeyType, typename ValueType, typename KeyComparator>
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::MoveAllTo(BPlusTreeInternalPage *recipient,
                                                const KeyType &middle_key) {
  int recipient_size = recipient->GetSize();
  if (recipient_size > 0) {
    recipient->SetKeyAt(recipient_size, middle_key);
  }
  recipient->SetValueAt(recipient_size, ValueAt(0));

  for (int i = 1; i < GetSize(); ++i) {
    recipient->SetKeyAt(recipient_size + i, KeyAt(i));
    recipient->SetValueAt(recipient_size + i, ValueAt(i));
  }

  recipient->IncreaseSize(GetSize());
  SetSize(0);
}

template <typename KeyType, typename ValueType, typename KeyComparator>
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::MoveHalfTo(BPlusTreeInternalPage *recipient,
                                                 const KeyType &middle_key) {
  int total = GetSize();
  int split = (total + 1) / 2;           // 内部节点分裂点计算

  // recipient 接收后半部分
  int recipient_idx = recipient->GetSize();
  if (recipient_idx > 0) {
    recipient->SetKeyAt(recipient_idx, middle_key);
  }

  // 把 split 位置的 child 指针给 recipient
  recipient->SetValueAt(recipient_idx, ValueAt(split));

  // 复制 split 之后的所有 key-value
  for (int i = split + 1; i < total; ++i) {
    recipient->SetKeyAt(recipient_idx + (i - split), KeyAt(i));
    recipient->SetValueAt(recipient_idx + (i - split), ValueAt(i));
  }

  recipient->IncreaseSize(total - split);
  SetSize(split);
}

template <typename KeyType, typename ValueType, typename KeyComparator>
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::MoveFirstToEndOf(BPlusTreeInternalPage *recipient,
                                                       const KeyType &middle_key) {
  if (GetSize() <= 1) return;

  int recipient_size = recipient->GetSize();

  // 把当前节点的第一个 child 移到 recipient 末尾
  if (recipient_size == 0) {
    recipient->SetValueAt(0, ValueAt(0));
  } else {
    recipient->SetKeyAt(recipient_size, middle_key);
    recipient->SetValueAt(recipient_size, ValueAt(0));
  }
  recipient->IncreaseSize(1);

  // 当前节点第一个元素被移除
  SetValueAt(0, ValueAt(1));
  for (int i = 1; i < GetSize() - 1; ++i) {
    SetKeyAt(i, KeyAt(i + 1));
    SetValueAt(i, ValueAt(i + 1));
  }
  IncreaseSize(-1);
}

template <typename KeyType, typename ValueType, typename KeyComparator>
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::MoveLastToFrontOf(BPlusTreeInternalPage *recipient,
                                                        const KeyType &middle_key) {
  if (GetSize() == 0) return;

  int last_idx = GetSize() - 1;
  KeyType last_key = KeyAt(last_idx);
  ValueType last_val = ValueAt(last_idx);

  IncreaseSize(-1);  // 先移除最后一个

  int recipient_size = recipient->GetSize();

  // 把 last_val 插入到 recipient 最前面
  if (recipient_size == 0) {
    recipient->SetValueAt(0, last_val);
    recipient->SetSize(1);
    return;
  }

  // 整体右移
  recipient->IncreaseSize(1);
  for (int i = recipient->GetSize() - 1; i >= 1; --i) {
    recipient->SetKeyAt(i, recipient->KeyAt(i - 1));
    recipient->SetValueAt(i, recipient->ValueAt(i - 1));
  }

  recipient->SetValueAt(0, last_val);
  recipient->SetKeyAt(1, last_key);   // 注意：middle_key 通常在 b_plus_tree.cpp 中已处理
}

}  // namespace onebase