#include "onebase/execution/executors/insert_executor.h"

#include "onebase/catalog/catalog.h"
#include "onebase/execution/executor_context.h"
#include "onebase/type/type_id.h"
#include "onebase/type/value.h"

namespace onebase {

InsertExecutor::InsertExecutor(ExecutorContext *exec_ctx, const InsertPlanNode *plan,
                               std::unique_ptr<AbstractExecutor> child_executor)
    : AbstractExecutor(exec_ctx), plan_(plan), child_executor_(std::move(child_executor)) {}

void InsertExecutor::Init() {
  has_inserted_ = false;
  if (child_executor_ != nullptr) {
    child_executor_->Init();
  }
}

auto InsertExecutor::Next(Tuple *tuple, RID *rid) -> bool {
  if (has_inserted_) {
    return false;
  }
  has_inserted_ = true;

  auto *catalog = GetExecutorContext()->GetCatalog();
  auto *table_info = catalog->GetTable(plan_->GetTableOid());
  if (table_info == nullptr) {
    *tuple = Tuple(std::vector<Value>{Value(TypeId::INTEGER, 0)});
    return true;
  }

  int32_t inserted = 0;
  Tuple child_row;
  RID child_rid;

  while (child_executor_ != nullptr && child_executor_->Next(&child_row, &child_rid)) {
    const auto rid_opt = table_info->table_->InsertTuple(child_row);
    if (!rid_opt.has_value()) {
      continue;
    }
    const RID new_rid = rid_opt.value();
    ++inserted;

    for (auto *idx : catalog->GetTableIndexes(table_info->name_)) {
      if (idx == nullptr || !idx->SupportsPointLookup()) {
        continue;
      }
      const uint32_t key_attr = idx->GetLookupAttr();
      if (const auto key = child_row.TryGetInlinedInteger(&table_info->schema_, key_attr)) {
        idx->InsertEntry(*key, new_rid);
      }
    }
  }

  *tuple = Tuple(std::vector<Value>{Value(TypeId::INTEGER, inserted)});
  return true;
}

}  // namespace onebase
