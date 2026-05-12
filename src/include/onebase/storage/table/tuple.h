#pragma once
#include <optional>
#include <string>
#include <vector>
#include "onebase/common/rid.h"
#include "onebase/type/value.h"

namespace onebase {

class Schema;  // forward declaration

class Tuple {
 public:
  Tuple() = default;
  explicit Tuple(std::vector<Value> values);
  Tuple(const Tuple &other) = default;
  auto operator=(const Tuple &other) -> Tuple & = default;
  ~Tuple() = default;

  auto GetRID() const -> RID { return rid_; }
  void SetRID(const RID &rid) { rid_ = rid; }

  auto GetData() const -> const char * { return data_.data(); }
  auto GetLength() const -> uint32_t { return static_cast<uint32_t>(data_.size()); }

  auto GetValue(uint32_t column_idx) const -> Value;
  auto GetValue(const Schema *schema, uint32_t column_idx) const -> Value;
  auto GetValues() const -> const std::vector<Value> & { return values_; }

  /** Rebuild tuple from `data_` using `physical_schema` offsets (heap rows + catalog schema). */
  auto RebuildFromPhysicalData(const Schema &physical_schema) const -> Tuple;

  /** Read inlined INTEGER at `column_idx` from serialized `data_` (for index/DML paths). */
  auto TryGetInlinedInteger(const Schema *schema, uint32_t column_idx) const -> std::optional<int32_t>;

  auto ToString() const -> std::string;

  void SerializeTo(char *dest) const;
  void DeserializeFrom(const char *src, uint32_t size);

 private:
  RID rid_{};
  std::vector<char> data_;
  std::vector<Value> values_;
};

}  // namespace onebase
