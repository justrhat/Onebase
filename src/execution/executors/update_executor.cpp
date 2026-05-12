#include "onebase/execution/executors/update_executor.h"

#include "onebase/catalog/catalog.h"
#include "onebase/execution/executor_context.h"
#include "onebase/type/type_id.h"
#include "onebase/type/value.h"

namespace onebase {

UpdateExecutor::UpdateExecutor(ExecutorContext *exec_ctx, const UpdatePlanNode *plan,
                               std::unique_ptr<AbstractExecutor> child_executor)
    : AbstractExecutor(exec_ctx), plan_(plan), child_executor_(std::move(child_executor)) {}

void UpdateExecutor::Init() {
  has_updated_ = false;
  if (child_executor_ != nullptr) {
    child_executor_->Init();
  }
}

auto UpdateExecutor::Next(Tuple *tuple, RID *rid) -> bool {
  if (has_updated_) {
    return false;
  }
  has_updated_ = true;

  auto *catalog = GetExecutorContext()->GetCatalog();
  auto *table_info = catalog->GetTable(plan_->GetTableOid());
  if (table_info == nullptr) {
    *tuple = Tuple(std::vector<Value>{Value(TypeId::INTEGER, 0)});
    return true;
  }

  int32_t updated = 0;
  Tuple row;
  RID row_rid;

  while (child_executor_ != nullptr && child_executor_->Next(&row, &row_rid)) {
    std::vector<Value> new_values;
    new_values.reserve(plan_->GetUpdateExpressions().size());
    for (const auto &expr : plan_->GetUpdateExpressions()) {
      new_values.push_back(expr->Evaluate(&row, &table_info->schema_));
    }
    Tuple new_tuple(std::move(new_values));

    for (auto *idx : catalog->GetTableIndexes(table_info->name_)) {
      if (idx == nullptr || !idx->SupportsPointLookup()) {
        continue;
      }
      const uint32_t key_attr = idx->GetLookupAttr();
      if (const auto old_key = row.TryGetInlinedInteger(&table_info->schema_, key_attr)) {
        idx->RemoveEntry(*old_key, row_rid);
      }
    }

    table_info->table_->UpdateTuple(row_rid, new_tuple);

    for (auto *idx : catalog->GetTableIndexes(table_info->name_)) {
      if (idx == nullptr || !idx->SupportsPointLookup()) {
        continue;
      }
      const uint32_t key_attr = idx->GetLookupAttr();
      if (const auto new_key = new_tuple.TryGetInlinedInteger(&table_info->schema_, key_attr)) {
        idx->InsertEntry(*new_key, row_rid);
      }
    }

    ++updated;
  }

  *tuple = Tuple(std::vector<Value>{Value(TypeId::INTEGER, updated)});
  return true;
}

}  // namespace onebase
