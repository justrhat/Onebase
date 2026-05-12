#include "onebase/execution/executors/hash_join_executor.h"

namespace onebase {

HashJoinExecutor::HashJoinExecutor(ExecutorContext *exec_ctx, const HashJoinPlanNode *plan,
                                    std::unique_ptr<AbstractExecutor> left_executor,
                                    std::unique_ptr<AbstractExecutor> right_executor)
    : AbstractExecutor(exec_ctx), plan_(plan),
      left_executor_(std::move(left_executor)), right_executor_(std::move(right_executor)) {}

void HashJoinExecutor::Init() {
  hash_table_.clear();
  result_tuples_.clear();
  cursor_ = 0;

  if (left_executor_ == nullptr || right_executor_ == nullptr) {
    return;
  }

  const Schema &left_schema = left_executor_->GetOutputSchema();
  const Schema &right_schema = right_executor_->GetOutputSchema();
  const auto &left_key = plan_->GetLeftKeyExpression();
  const auto &right_key = plan_->GetRightKeyExpression();

  left_executor_->Init();
  Tuple left_tuple;
  RID left_rid;
  while (left_executor_->Next(&left_tuple, &left_rid)) {
    const Value k = left_key->Evaluate(&left_tuple, &left_schema);
    hash_table_[k.ToString()].push_back(left_tuple);
  }

  right_executor_->Init();
  Tuple right_tuple;
  RID right_rid;
  while (right_executor_->Next(&right_tuple, &right_rid)) {
    const Value rk = right_key->Evaluate(&right_tuple, &right_schema);
    auto it = hash_table_.find(rk.ToString());
    if (it == hash_table_.end()) {
      continue;
    }
    for (const auto &left_row : it->second) {
      std::vector<Value> values;
      values.reserve(left_schema.GetColumnCount() + right_schema.GetColumnCount());
      for (uint32_t i = 0; i < left_schema.GetColumnCount(); ++i) {
        values.push_back(left_row.GetValue(&left_schema, i));
      }
      for (uint32_t i = 0; i < right_schema.GetColumnCount(); ++i) {
        values.push_back(right_tuple.GetValue(&right_schema, i));
      }
      result_tuples_.emplace_back(std::move(values));
    }
  }
}

auto HashJoinExecutor::Next(Tuple *tuple, RID *rid) -> bool {
  if (cursor_ >= result_tuples_.size()) {
    return false;
  }
  *tuple = result_tuples_[cursor_++];
  return true;
}

}  // namespace onebase
