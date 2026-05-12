#include "onebase/storage/index/b_plus_tree_iterator.h"

#include "onebase/buffer/buffer_pool_manager.h"
#include "onebase/common/exception.h"
#include "onebase/storage/page/b_plus_tree_leaf_page.h"
#include "onebase/storage/page/page.h"

namespace onebase {

template class BPlusTreeIterator<int, RID, std::less<int>>;

template <typename KeyType, typename ValueType, typename KeyComparator>
BPLUSTREE_ITERATOR_TYPE::BPlusTreeIterator(page_id_t page_id, int index, BufferPoolManager *bpm)
    : page_id_(page_id), index_(index), bpm_(bpm) {}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto BPLUSTREE_ITERATOR_TYPE::IsEnd() const -> bool {
  return page_id_ == INVALID_PAGE_ID;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto BPLUSTREE_ITERATOR_TYPE::operator*() -> const std::pair<KeyType, ValueType> & {
  if (IsEnd() || bpm_ == nullptr) {
    throw OneBaseException("BPlusTreeIterator::operator* on invalid iterator", ExceptionType::OUT_OF_RANGE);
  }
  Page *page = bpm_->FetchPage(page_id_);
  if (page == nullptr) {
    throw OneBaseException("BPlusTreeIterator::operator* FetchPage failed", ExceptionType::OUT_OF_RANGE);
  }
  auto *leaf = reinterpret_cast<BPlusTreeLeafPage<KeyType, ValueType, KeyComparator> *>(page->GetData());
  if (index_ < 0 || index_ >= leaf->GetSize()) {
    static_cast<void>(bpm_->UnpinPage(page_id_, false));
    throw OneBaseException("BPlusTreeIterator::operator* index out of range", ExceptionType::OUT_OF_RANGE);
  }
  current_.first = leaf->KeyAt(index_);
  current_.second = leaf->ValueAt(index_);
  static_cast<void>(bpm_->UnpinPage(page_id_, false));
  return current_;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto BPLUSTREE_ITERATOR_TYPE::operator++() -> BPlusTreeIterator & {
  if (IsEnd() || bpm_ == nullptr) {
    return *this;
  }
  Page *page = bpm_->FetchPage(page_id_);
  if (page == nullptr) {
    throw OneBaseException("BPlusTreeIterator::operator++ FetchPage failed", ExceptionType::OUT_OF_RANGE);
  }
  auto *leaf = reinterpret_cast<BPlusTreeLeafPage<KeyType, ValueType, KeyComparator> *>(page->GetData());

  if (index_ + 1 < leaf->GetSize()) {
    ++index_;
    static_cast<void>(bpm_->UnpinPage(page_id_, false));
    return *this;
  }

  const page_id_t first_next = leaf->GetNextPageId();
  static_cast<void>(bpm_->UnpinPage(page_id_, false));

  if (first_next == INVALID_PAGE_ID) {
    page_id_ = INVALID_PAGE_ID;
    index_ = 0;
    return *this;
  }

  page_id_t cur = first_next;
  while (cur != INVALID_PAGE_ID) {
    Page *np = bpm_->FetchPage(cur);
    if (np == nullptr) {
      page_id_ = INVALID_PAGE_ID;
      index_ = 0;
      return *this;
    }
    auto *nl = reinterpret_cast<BPlusTreeLeafPage<KeyType, ValueType, KeyComparator> *>(np->GetData());
    if (nl->GetSize() > 0) {
      page_id_ = cur;
      index_ = 0;
      static_cast<void>(bpm_->UnpinPage(cur, false));
      return *this;
    }
    const page_id_t nn = nl->GetNextPageId();
    static_cast<void>(bpm_->UnpinPage(cur, false));
    cur = nn;
  }
  page_id_ = INVALID_PAGE_ID;
  index_ = 0;
  return *this;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto BPLUSTREE_ITERATOR_TYPE::operator==(const BPlusTreeIterator &other) const -> bool {
  return page_id_ == other.page_id_ && index_ == other.index_;
}

template <typename KeyType, typename ValueType, typename KeyComparator>
auto BPLUSTREE_ITERATOR_TYPE::operator!=(const BPlusTreeIterator &other) const -> bool {
  return !(*this == other);
}

}  // namespace onebase
