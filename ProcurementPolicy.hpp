#pragma once

#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <vector>

#include "Supplier.hpp"
#include "Types.hpp"

namespace inventorymanager {

struct ProcurementContext {
    InventorySnapshot inventory_on_hand;
    const DemandForecast& demand_forecast;
    const std::vector<Order>& pending_orders;
    const std::unordered_map<SupplierId, Supplier>& suppliers;
    const SupplierItemMap& supplier_items;
    int current_time = 0;
};

class ProcurementPolicy {
public:
    virtual ~ProcurementPolicy() = default;
    [[nodiscard]] virtual std::vector<ProcurementDecision>
    Decide(const ProcurementContext& context) const = 0;
};

using DiscreteProcurementPolicy = ProcurementPolicy;

namespace detail {
[[nodiscard]] inline Quantity SaturatingAdd(Quantity a, Quantity b) {
    const Quantity max = std::numeric_limits<Quantity>::max();
    return (max - a < b) ? max : a + b;
}

[[nodiscard]] inline Quantity InventoryOnHand(const ProcurementContext& context, ItemId item_id) {
    auto it = context.inventory_on_hand.find(item_id);
    return it == context.inventory_on_hand.end() ? 0 : it->second;
}

[[nodiscard]] inline Quantity InventoryPosition(const ProcurementContext& context, ItemId item_id) {
    Quantity on_order = 0;
    for (const auto& order : context.pending_orders) {
        if (order.item_id == item_id) on_order = SaturatingAdd(on_order, order.quantity);
    }
    return SaturatingAdd(InventoryOnHand(context, item_id), on_order);
}
} // namespace detail

class BaseStockPolicy final : public ProcurementPolicy {
private:
    std::unordered_map<ItemId, Quantity> base_stock_levels_;

public:
    explicit BaseStockPolicy(std::unordered_map<ItemId, Quantity> levels)
        : base_stock_levels_(std::move(levels)) {}

    [[nodiscard]] std::vector<ProcurementDecision>
    Decide(const ProcurementContext& context) const override {
        std::vector<ProcurementDecision> decisions;
        for (const auto& [item_id, target] : base_stock_levels_) {
            const Quantity position = detail::InventoryPosition(context, item_id);
            if (position < target) decisions.push_back({item_id, target - position, std::nullopt});
        }
        return decisions;
    }
};

class ReorderPointPolicy final : public ProcurementPolicy {
public:
    struct Parameters {
        Quantity reorder_point = 0;
        Quantity order_up_to = 0;
        std::optional<SupplierId> supplier_id = std::nullopt;
    };

private:
    std::unordered_map<ItemId, Parameters> params_;

public:
    explicit ReorderPointPolicy(std::unordered_map<ItemId, Parameters> params)
        : params_(std::move(params)) {
        for (const auto& [_, p] : params_) {
            if (p.order_up_to < p.reorder_point) {
                throw std::invalid_argument("order_up_to must be >= reorder_point");
            }
        }
    }

    [[nodiscard]] std::vector<ProcurementDecision>
    Decide(const ProcurementContext& context) const override {
        std::vector<ProcurementDecision> decisions;
        for (const auto& [item_id, p] : params_) {
            const Quantity position = detail::InventoryPosition(context, item_id);
            if (position <= p.reorder_point && position < p.order_up_to) {
                decisions.push_back({item_id, p.order_up_to - position, p.supplier_id});
            }
        }
        return decisions;
    }
};

class ForecastAwareBaseStockPolicy final : public ProcurementPolicy {
public:
    struct Parameters {
        Quantity safety_stock = 0;
        std::optional<SupplierId> supplier_id = std::nullopt;
    };

private:
    std::unordered_map<ItemId, Parameters> params_;

public:
    explicit ForecastAwareBaseStockPolicy(std::unordered_map<ItemId, Parameters> params)
        : params_(std::move(params)) {}

    [[nodiscard]] std::vector<ProcurementDecision>
    Decide(const ProcurementContext& context) const override {
        std::vector<ProcurementDecision> decisions;
        for (const auto& [item_id, p] : params_) {
            auto fit = context.demand_forecast.find(item_id);
            if (fit == context.demand_forecast.end()) continue;
            const Quantity target = detail::SaturatingAdd(ExpectedDemandRoundedUp(fit->second), p.safety_stock);
            const Quantity position = detail::InventoryPosition(context, item_id);
            if (position < target) decisions.push_back({item_id, target - position, p.supplier_id});
        }
        return decisions;
    }

private:
    [[nodiscard]] static Quantity ExpectedDemandRoundedUp(const std::vector<DemandDistribution>& forecast) {
        long double expected = 0.0L;
        for (const auto& dist : forecast) {
            for (std::size_t k = 0; k < dist.size(); ++k) {
                expected += static_cast<long double>(k) * static_cast<long double>(dist[k]);
            }
        }
        if (expected >= static_cast<long double>(std::numeric_limits<Quantity>::max())) {
            return std::numeric_limits<Quantity>::max();
        }
        return static_cast<Quantity>(std::ceil(static_cast<double>(expected)));
    }
};

} // namespace inventorymanager
