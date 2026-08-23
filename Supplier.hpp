#pragma once

#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

#include "CostFunction.hpp"
#include "Types.hpp"

namespace inventorymanager {

struct Supplier {
    SupplierId id = 0;
    std::string name;
};

struct SupplierItemKey {
    ItemId item_id = 0;
    SupplierId supplier_id = 0;

    [[nodiscard]] bool operator==(const SupplierItemKey& other) const noexcept {
        return item_id == other.item_id && supplier_id == other.supplier_id;
    }
};

struct SupplierItemKeyHash {
    [[nodiscard]] std::size_t operator()(const SupplierItemKey& key) const noexcept {
        const auto a = static_cast<std::size_t>(key.item_id);
        const auto b = static_cast<std::size_t>(key.supplier_id);
        return (a << 16U) ^ (b + 0x9e3779b97f4a7c15ULL + (a << 6U) + (a >> 2U));
    }
};

struct SupplierItem {
    ItemId item_id = 0;
    SupplierId supplier_id = 0;
    uint32_t lead_time = 0;
    double acceptance_probability = 1.0;
    std::shared_ptr<const CostF> cost_function;
    Quantity minimum_order_quantity = 1;
    Quantity lot_size = 1;
    Quantity capacity_per_period = std::numeric_limits<Quantity>::max();

    [[nodiscard]] bool IsAvailable() const noexcept {
        return item_id != 0 && supplier_id != 0 && capacity_per_period > 0;
    }

    [[nodiscard]] bool AcceptsOrder(std::mt19937_64& rng) const {
        if (acceptance_probability >= 1.0) return true;
        if (acceptance_probability <= 0.0) return false;
        std::bernoulli_distribution accepted(acceptance_probability);
        return accepted(rng);
    }

    [[nodiscard]] double OrderCost(Quantity quantity, int time) const {
        return cost_function ? (*cost_function)(quantity, time) : 0.0;
    }

    [[nodiscard]] std::optional<Quantity> NormalizeQuantity(Quantity requested_quantity) const {
        if (!IsAvailable() || requested_quantity == 0 || lot_size == 0) return std::nullopt;
        Quantity quantity = requested_quantity;
        if (quantity < minimum_order_quantity) quantity = minimum_order_quantity;
        const Quantity remainder = quantity % lot_size;
        if (remainder != 0) {
            const Quantity increment = lot_size - remainder;
            if (std::numeric_limits<Quantity>::max() - quantity < increment) return std::nullopt;
            quantity += increment;
        }
        if (quantity > capacity_per_period) return std::nullopt;
        return quantity;
    }
};

using SupplierItemMap = std::unordered_map<SupplierItemKey, SupplierItem, SupplierItemKeyHash>;

} // namespace inventorymanager
