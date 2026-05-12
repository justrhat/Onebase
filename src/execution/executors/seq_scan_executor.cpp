#include "onebase/execution/executors/seq_scan_executor.h"

#include <stdexcept>

#include "onebase/catalog/catalog.h"
#include "onebase/execution/executor_context.h"
#include "onebase/type/type_id.h"

namespace onebase {

SeqScanExecutor::SeqScanExecutor(ExecutorContext *exec_ctx, const SeqScanPlanNode *plan)
    : AbstractExecutor(exec_ctx), plan_(plan) {}

void SeqScanExecutor::Init() {
  table_info_ = GetExecutorContext()->GetCatalog()->GetTable(plan_->GetTableOid());
  if (table_info_ == nullptr) {
    throw std::runtime_error("SeqScanExecutor::Init: table oid not found in catalog");
  }
  iter_ = table_info_->table_->Begin();
  end_ = table_info_->table_->End();
}

auto SeqScanExecutor::Next(Tuple *tuple, RID *rid) -> bool {
  const Schema *schema = &table_info_->schema_;
  const auto &predicate = plan_->GetPredicate();

  while (iter_ != end_) {
    Tuple row = *iter_;
    const RID current_rid = iter_.GetRID();
    ++iter_;

    if (predicate == nullptr) {
      *tuple = row.RebuildFromPhysicalData(table_info_->schema_);
      *rid = current_rid;
      return true;
    }

    const Value pred_val = predicate->Evaluate(&row, schema);
    if (!pred_val.IsNull() && pred_val.GetTypeId() == TypeId::BOOLEAN && pred_val.GetAsBoolean()) {
      *tuple = row.RebuildFromPhysicalData(table_info_->schema_);
      *rid = current_rid;
      return true;
    }
  }
  return false;
}

}  // namespace onebase
