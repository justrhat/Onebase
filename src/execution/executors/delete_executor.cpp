#include "onebase/execution/executors/delete_executor.h"

#include "onebase/catalog/catalog.h"
#include "onebase/execution/executor_context.h"
#include "onebase/type/type_id.h"
#include "onebase/type/value.h"

namespace onebase {

DeleteExecutor::DeleteExecutor(ExecutorContext *exec_ctx, const DeletePlanNode *plan,
                               std::unique_ptr<AbstractExecutor> child_executor)
    : AbstractExecutor(exec_ctx), plan_(plan), child_executor_(std::move(child_executor)) {}

void DeleteExecutor::Init() {
  has_deleted_ = false;
  if (child_executor_ != nullptr) {
    child_executor_->Init();
  }
}

auto DeleteExecutor::Next(Tuple *tuple, RID *rid) -> bool {
  if (has_deleted_) {
    return false;
  }
  has_deleted_ = true;

  auto *catalog = GetExecutorContext()->GetCatalog();
  auto *table_info = catalog->GetTable(plan_->GetTableOid());
  if (table_info == nullptr) {
    *tuple = Tuple(std::vector<Value>{Value(TypeId::INTEGER, 0)});
    return true;
  }

  int32_t deleted = 0;
  Tuple row;
  RID row_rid;

  while (child_executor_ != nullptr && child_executor_->Next(&row, &row_rid)) {
    for (auto *idx : catalog->GetTableIndexes(table_info->name_)) {
      if (idx == nullptr || !idx->SupportsPointLookup()) {
        continue;
      }
      const uint32_t key_attr = idx->GetLookupAttr();
      if (const auto key = row.TryGetInlinedInteger(&table_info->schema_, key_attr)) {
        idx->RemoveEntry(*key, row_rid);
      }
    }
    table_info->table_->DeleteTuple(row_rid);
    ++deleted;
  }

  *tuple = Tuple(std::vector<Value>{Value(TypeId::INTEGER, deleted)});
  return true;
}

}  // namespace onebase
