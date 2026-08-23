#pragma once

#include <cstdint>
#include <optional>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace inventorymanager {

using ItemId = uint32_t;
using SupplierId = uint16_t;
using Quantity = uint64_t;
using DemandDistribution = std::vector<double>;
using DemandForecast = std::unordered_map<ItemId, std::vector<DemandDistribution>>;
using InventorySnapshot = std::unordered_map<ItemId, Quantity>;

struct Item {
    ItemId id = 0;
    std::string name;
};

class ItemCatalog {
private:
    std::unordered_map<ItemId, Item> items_by_id_;
    std::unordered_map<std::string, ItemId> ids_by_name_;
    ItemId next_id_ = 1;

public:
    [[nodiscard]] ItemId Register(std::string name) {
        if (name.empty()) throw std::invalid_argument("item name must not be empty");
        auto existing = ids_by_name_.find(name);
        if (existing != ids_by_name_.end()) return existing->second;
        const ItemId id = next_id_++;
        ids_by_name_.emplace(name, id);
        items_by_id_.emplace(id, Item{id, std::move(name)});
        return id;
    }

    [[nodiscard]] bool Contains(ItemId id) const { return items_by_id_.find(id) != items_by_id_.end(); }

    [[nodiscard]] std::optional<ItemId> FindId(const std::string& name) const {
        auto it = ids_by_name_.find(name);
        if (it == ids_by_name_.end()) return std::nullopt;
        return it->second;
    }

    [[nodiscard]] const Item& Get(ItemId id) const {
        auto it = items_by_id_.find(id);
        if (it == items_by_id_.end()) throw std::out_of_range("unknown item id");
        return it->second;
    }

    [[nodiscard]] const std::string& Name(ItemId id) const { return Get(id).name; }
    [[nodiscard]] const std::unordered_map<ItemId, Item>& Items() const { return items_by_id_; }
};

struct Order {
    ItemId item_id = 0;
    Quantity quantity = 0;
    int placed_time = 0;
    int arrival_time = 0;
    SupplierId supplier_id = 0;
};

struct Demand {
    ItemId item_id = 0;
    Quantity quantity = 0;
    int time = 0;
};

struct DemandResult {
    Demand demand;
    Quantity fulfilled = 0;
    Quantity unfulfilled = 0;
};

struct InventoryChange {
    ItemId item_id = 0;
    int64_t change = 0;
};

struct ProcurementDecision {
    ItemId item_id = 0;
    Quantity quantity = 0;
    std::optional<SupplierId> supplier_id = std::nullopt;
};

} // namespace inventorymanager
