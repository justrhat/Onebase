#include "onebase/execution/executors/sort_executor.h"

#include <algorithm>

#include "onebase/type/type_id.h"
#include "onebase/type/value.h"

namespace onebase {

SortExecutor::SortExecutor(ExecutorContext *exec_ctx, const SortPlanNode *plan,
                           std::unique_ptr<AbstractExecutor> child_executor)
    : AbstractExecutor(exec_ctx), plan_(plan), child_executor_(std::move(child_executor)) {}

void SortExecutor::Init() {
  sorted_tuples_.clear();
  cursor_ = 0;

  if (child_executor_ == nullptr) {
    return;
  }

  const Schema &schema = child_executor_->GetOutputSchema();
  child_executor_->Init();

  Tuple row;
  RID rid;
  while (child_executor_->Next(&row, &rid)) {
    sorted_tuples_.push_back(row);
  }

  const auto &order_bys = plan_->GetOrderBys();
  std::sort(sorted_tuples_.begin(), sorted_tuples_.end(),
            [&order_bys, &schema](const Tuple &a, const Tuple &b) -> bool {
              for (const auto &[ascending, expr] : order_bys) {
                const Value va = expr->Evaluate(&a, &schema);
                const Value vb = expr->Evaluate(&b, &schema);

                const Value less = va.CompareLessThan(vb);
                const Value greater = va.CompareGreaterThan(vb);
                const bool is_less = !less.IsNull() && less.GetTypeId() == TypeId::BOOLEAN && less.GetAsBoolean();
                const bool is_greater =
                    !greater.IsNull() && greater.GetTypeId() == TypeId::BOOLEAN && greater.GetAsBoolean();

                if (is_less) {
                  return ascending;
                }
                if (is_greater) {
                  return !ascending;
                }
              }
              return false;
            });
}

auto SortExecutor::Next(Tuple *tuple, RID *rid) -> bool {
  if (cursor_ >= sorted_tuples_.size()) {
    return false;
  }
  *tuple = sorted_tuples_[cursor_++];
  return true;
}

}  // namespace onebase
