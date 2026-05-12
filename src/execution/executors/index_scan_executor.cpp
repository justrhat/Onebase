#include "onebase/execution/executors/index_scan_executor.h"

#include <stdexcept>

#include "onebase/catalog/catalog.h"
#include "onebase/storage/table/tuple.h"
#include "onebase/execution/executor_context.h"
#include "onebase/type/type_id.h"

namespace onebase {

IndexScanExecutor::IndexScanExecutor(ExecutorContext *exec_ctx, const IndexScanPlanNode *plan)
    : AbstractExecutor(exec_ctx), plan_(plan) {}

void IndexScanExecutor::Init() {
  table_info_ = GetExecutorContext()->GetCatalog()->GetTable(plan_->GetTableOid());
  index_info_ = GetExecutorContext()->GetCatalog()->GetIndex(plan_->GetIndexOid());
  if (table_info_ == nullptr || index_info_ == nullptr) {
    throw std::runtime_error("IndexScanExecutor::Init: invalid table or index oid");
  }

  matching_rids_.clear();
  cursor_ = 0;

  const auto &lookup_expr = plan_->GetLookupKey();
  if (lookup_expr == nullptr) {
    return;
  }

  const Value key_val = lookup_expr->Evaluate(nullptr, nullptr);
  if (key_val.IsNull() || key_val.GetTypeId() != TypeId::INTEGER || !index_info_->SupportsPointLookup()) {
    return;
  }

  if (const auto *rids = index_info_->LookupInteger(key_val.GetAsInteger())) {
    matching_rids_ = *rids;
  }
}

auto IndexScanExecutor::Next(Tuple *tuple, RID *rid) -> bool {
  const Schema *schema = &table_info_->schema_;
  const auto &predicate = plan_->GetPredicate();

  while (cursor_ < matching_rids_.size()) {
    const RID current_rid = matching_rids_[cursor_++];
    Tuple row = table_info_->table_->GetTuple(current_rid);

    if (predicate != nullptr) {
      const Value pred_val = predicate->Evaluate(&row, schema);
      if (pred_val.IsNull() || pred_val.GetTypeId() != TypeId::BOOLEAN || !pred_val.GetAsBoolean()) {
        continue;
      }
    }

    *tuple = row.RebuildFromPhysicalData(table_info_->schema_);
    *rid = current_rid;
    return true;
  }
  return false;
}

}  // namespace onebase
