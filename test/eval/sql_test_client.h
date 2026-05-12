#pragma once

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <initializer_list>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "onebase/binder/binder.h"
#include "onebase/catalog/catalog.h"
#include "onebase/catalog/schema.h"
#include "onebase/execution/plans/plan_nodes.h"
#include "onebase/optimizer/optimizer.h"
#include "onebase/server/onebase_instance.h"
#include "onebase/storage/table/tuple.h"
#include "onebase/type/type_id.h"
#include "onebase/type/value.h"

namespace onebase::eval {

/** Root is scan (optionally under sort/limit): use catalog table layout for GetValue offsets. */
inline auto PhysicalRowSchemaForPlan(onebase::Catalog *catalog, const onebase::AbstractPlanNodeRef &plan)
    -> const onebase::Schema * {
  if (catalog == nullptr || plan == nullptr) {
    return nullptr;
  }
  onebase::AbstractPlanNodeRef cur = plan;
  for (int depth = 0; depth < 8 && cur != nullptr; ++depth) {
    switch (cur->GetType()) {
      case onebase::PlanType::SEQ_SCAN: {
        const auto *sn = dynamic_cast<const onebase::SeqScanPlanNode *>(cur.get());
        if (sn == nullptr) {
          return nullptr;
        }
        if (onebase::TableInfo *ti = catalog->GetTable(sn->GetTableOid())) {
          return &ti->schema_;
        }
        return nullptr;
      }
      case onebase::PlanType::INDEX_SCAN: {
        const auto *in = dynamic_cast<const onebase::IndexScanPlanNode *>(cur.get());
        if (in == nullptr) {
          return nullptr;
        }
        if (onebase::TableInfo *ti = catalog->GetTable(in->GetTableOid())) {
          return &ti->schema_;
        }
        return nullptr;
      }
      case onebase::PlanType::LIMIT:
      case onebase::PlanType::SORT:
        if (!cur->GetChildren().empty()) {
          cur = cur->GetChildAt(0);
          continue;
        }
        return nullptr;
      default:
        return nullptr;
    }
  }
  return nullptr;
}

inline auto TrimCopy(std::string text) -> std::string {
  auto is_not_space = [](unsigned char ch) { return !std::isspace(ch); };
  text.erase(text.begin(), std::find_if(text.begin(), text.end(), is_not_space));
  text.erase(std::find_if(text.rbegin(), text.rend(), is_not_space).base(), text.end());
  return text;
}

inline auto StripTrailingSemicolon(std::string text) -> std::string {
  text = TrimCopy(std::move(text));
  while (!text.empty() && text.back() == ';') {
    text.pop_back();
    text = TrimCopy(std::move(text));
  }
  return text;
}

class Table {
 public:
  auto GetColumnCount() const -> size_t { return headers_.size(); }
  auto GetRowCount() const -> size_t { return rows_.size(); }
  auto GetHeader(size_t idx) const -> const std::string & { return headers_.at(idx); }
  auto GetRow(size_t idx) const -> const std::vector<std::string> & { return rows_.at(idx); }
  auto GetHeaders() const -> const std::vector<std::string> & { return headers_; }
  auto GetRows() const -> const std::vector<std::vector<std::string>> & { return rows_; }

  auto FindColumn(const std::string &name) const -> int {
    for (size_t i = 0; i < headers_.size(); ++i) {
      if (headers_[i] == name) {
        return static_cast<int>(i);
      }
    }
    return -1;
  }

 private:
  friend class SqlTestClient;
  std::vector<std::string> headers_;
  std::vector<std::vector<std::string>> rows_;
};

class SqlTestClient {
 public:
  explicit SqlTestClient(std::string test_name, size_t buffer_pool_size = 64)
      : db_name_("__sql_eval_" + TrimCopy(std::move(test_name)) + "_" +
                 std::to_string(reinterpret_cast<uintptr_t>(this)) + ".db"),
        instance_(std::make_unique<OneBaseInstance>(db_name_, buffer_pool_size)) {}

  SqlTestClient(const SqlTestClient &) = delete;
  auto operator=(const SqlTestClient &) -> SqlTestClient & = delete;

  ~SqlTestClient() {
    if (instance_ != nullptr && instance_->GetDiskManager() != nullptr) {
      instance_->GetDiskManager()->ShutDown();
    }
    instance_.reset();
    std::remove(db_name_.c_str());
  }

  auto GetCatalog() -> Catalog * { return instance_->GetCatalog(); }

  auto BindQuery(const std::string &sql) -> AbstractPlanNodeRef {
    Binder binder(GetCatalog());
    return binder.BindQuery(sql);
  }

  auto OptimizeQuery(const AbstractPlanNodeRef &plan) -> AbstractPlanNodeRef {
    Optimizer optimizer(GetCatalog());
    return optimizer.Optimize(plan);
  }

  auto ExecutePlan(const AbstractPlanNodeRef &plan) -> Table {
    std::vector<Tuple> tuples;
    instance_->GetExecutionEngine()->Execute(plan, &tuples);

    Table table;
    const auto &out_schema = plan->GetOutputSchema();
    const onebase::Schema *phys_schema = PhysicalRowSchemaForPlan(GetCatalog(), plan);
    const onebase::Schema *extract_schema = phys_schema;
    if (extract_schema == nullptr ||
        extract_schema->GetColumnCount() != out_schema.GetColumnCount()) {
      extract_schema = &out_schema;
    }
    for (uint32_t i = 0; i < out_schema.GetColumnCount(); ++i) {
      table.headers_.push_back(out_schema.GetColumn(i).GetName());
    }
    for (const auto &tuple : tuples) {
      std::vector<std::string> row;
      row.reserve(out_schema.GetColumnCount());
      for (uint32_t i = 0; i < out_schema.GetColumnCount(); ++i) {
        row.push_back(tuple.GetValue(extract_schema, i).ToString());
      }
      table.rows_.push_back(std::move(row));
    }
    return table;
  }

  auto CreateTable(const std::string &table_name, const Schema &schema) -> TableInfo * {
    return GetCatalog()->CreateTable(table_name, schema);
  }

  auto SeedTable(const std::string &table_name,
                 std::initializer_list<std::vector<Value>> rows) -> void {
    std::vector<std::vector<Value>> copied_rows(rows.begin(), rows.end());
    SeedTable(table_name, copied_rows);
  }

  auto SeedTable(const std::string &table_name, const std::vector<std::vector<Value>> &rows) -> void {
    auto *table = GetCatalog()->GetTable(table_name);
    if (table == nullptr) {
      throw std::runtime_error("Table not found: " + table_name);
    }
    for (const auto &row_values : rows) {
      auto inserted = table->table_->InsertTuple(Tuple(row_values));
      if (!inserted.has_value()) {
        throw std::runtime_error("Failed to seed table: " + table_name);
      }
    }
  }

  auto ExecuteQuery(const std::string &sql) -> Table {
    return ExecutePlan(OptimizeQuery(BindQuery(sql)));
  }

  auto ExecuteCommand(const std::string &sql) -> std::string {
    auto table = ExecuteQuery(sql);
    if (table.GetRowCount() != 1 || table.GetColumnCount() != 1) {
      throw std::runtime_error("Expected a single-cell command result");
    }
    return table.GetRow(0)[0];
  }

 private:
  std::string db_name_;
  std::unique_ptr<OneBaseInstance> instance_;
};

}  // namespace onebase::eval
