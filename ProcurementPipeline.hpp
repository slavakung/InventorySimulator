#pragma once

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

#include "ProcurementPolicy.hpp"

namespace inventorymanager {

struct InventoryTarget {
    ItemId item_id = 0;
    Quantity target_position = 0;
};

class InventoryTargetGenerator {
public:
    virtual ~InventoryTargetGenerator() = default;
    [[nodiscard]] virtual std::vector<InventoryTarget>
    GenerateTargets(const ProcurementContext& context) const = 0;
};

class FixedBaseStockTargetGenerator final : public InventoryTargetGenerator {
    std::unordered_map<ItemId, Quantity> targets_;
public:
    explicit FixedBaseStockTargetGenerator(std::unordered_map<ItemId, Quantity> targets)
        : targets_(std::move(targets)) {}
    [[nodiscard]] std::vector<InventoryTarget>
    GenerateTargets(const ProcurementContext&) const override {
        std::vector<InventoryTarget> out;
        out.reserve(targets_.size());
        for (const auto& [item, target] : targets_) out.push_back({item, target});
        return out;
    }
};

class ForecastTargetGenerator final : public InventoryTargetGenerator {
    std::unordered_map<ItemId, Quantity> safety_stock_;
public:
    explicit ForecastTargetGenerator(std::unordered_map<ItemId, Quantity> safety_stock)
        : safety_stock_(std::move(safety_stock)) {}
    [[nodiscard]] std::vector<InventoryTarget>
    GenerateTargets(const ProcurementContext& context) const override {
        std::vector<InventoryTarget> out;
        for (const auto& [item, safety] : safety_stock_) {
            auto it = context.demand_forecast.find(item);
            if (it == context.demand_forecast.end()) continue;
            long double expected = 0.0L;
            for (const auto& bucket : it->second)
                for (std::size_t k = 0; k < bucket.size(); ++k)
                    expected += static_cast<long double>(k) * bucket[k];
            const auto maxq = std::numeric_limits<Quantity>::max();
            Quantity target = expected >= static_cast<long double>(maxq)
                ? maxq : static_cast<Quantity>(std::ceil(static_cast<double>(expected)));
            target = detail::SaturatingAdd(target, safety);
            out.push_back({item, target});
        }
        return out;
    }
};

class SupplierSelector {
public:
    virtual ~SupplierSelector() = default;
    [[nodiscard]] virtual std::optional<SupplierId>
    Select(ItemId item_id, Quantity requested, const ProcurementContext& context) const = 0;
};

class FirstAvailableSupplierSelector final : public SupplierSelector {
public:
    [[nodiscard]] std::optional<SupplierId>
    Select(ItemId item_id, Quantity, const ProcurementContext& context) const override {
        std::optional<SupplierId> best;
        for (const auto& [key, contract] : context.supplier_items) {
            if (key.item_id == item_id && contract.IsAvailable() && (!best || key.supplier_id < *best))
                best = key.supplier_id;
        }
        return best;
    }
};

class LowestCostSupplierSelector final : public SupplierSelector {
public:
    [[nodiscard]] std::optional<SupplierId>
    Select(ItemId item_id, Quantity requested, const ProcurementContext& context) const override {
        std::optional<SupplierId> best;
        double best_cost = std::numeric_limits<double>::infinity();
        for (const auto& [key, contract] : context.supplier_items) {
            if (key.item_id != item_id) continue;
            auto normalized = contract.NormalizeQuantity(requested);
            if (!normalized) continue;
            const double cost = contract.OrderCost(*normalized, context.current_time);
            if (cost < best_cost || (cost == best_cost && (!best || key.supplier_id < *best))) {
                best_cost = cost; best = key.supplier_id;
            }
        }
        return best;
    }
};

class FastestSupplierSelector final : public SupplierSelector {
public:
    [[nodiscard]] std::optional<SupplierId>
    Select(ItemId item_id, Quantity requested, const ProcurementContext& context) const override {
        std::optional<SupplierId> best;
        uint32_t best_lead = std::numeric_limits<uint32_t>::max();
        for (const auto& [key, contract] : context.supplier_items) {
            if (key.item_id != item_id || !contract.NormalizeQuantity(requested)) continue;
            if (contract.lead_time < best_lead) { best_lead = contract.lead_time; best = key.supplier_id; }
        }
        return best;
    }
};

class OrderOptimizer {
public:
    virtual ~OrderOptimizer() = default;
    [[nodiscard]] virtual std::optional<ProcurementDecision>
    Optimize(ItemId item_id, Quantity gap, std::optional<SupplierId> supplier,
             const ProcurementContext& context) const = 0;
};

class ContractAwareOrderOptimizer final : public OrderOptimizer {
public:
    [[nodiscard]] std::optional<ProcurementDecision>
    Optimize(ItemId item_id, Quantity gap, std::optional<SupplierId> supplier,
             const ProcurementContext& context) const override {
        if (!supplier || gap == 0) return std::nullopt;
        auto it = context.supplier_items.find(SupplierItemKey{item_id, *supplier});
        if (it == context.supplier_items.end()) return std::nullopt;
        auto normalized = it->second.NormalizeQuantity(gap);
        if (!normalized) return std::nullopt;
        return ProcurementDecision{item_id, *normalized, supplier};
    }
};

class ProcurementPipelinePolicy final : public ProcurementPolicy {
    std::unique_ptr<InventoryTargetGenerator> target_generator_;
    std::unique_ptr<SupplierSelector> supplier_selector_;
    std::unique_ptr<OrderOptimizer> order_optimizer_;
public:
    ProcurementPipelinePolicy(std::unique_ptr<InventoryTargetGenerator> targets,
                              std::unique_ptr<SupplierSelector> selector,
                              std::unique_ptr<OrderOptimizer> optimizer)
        : target_generator_(std::move(targets)), supplier_selector_(std::move(selector)),
          order_optimizer_(std::move(optimizer)) {
        if (!target_generator_ || !supplier_selector_ || !order_optimizer_)
            throw std::invalid_argument("procurement pipeline components must not be null");
    }

    [[nodiscard]] std::vector<ProcurementDecision>
    Decide(const ProcurementContext& context) const override {
        std::vector<ProcurementDecision> out;
        for (const auto& target : target_generator_->GenerateTargets(context)) {
            const Quantity position = detail::InventoryPosition(context, target.item_id);
            if (position >= target.target_position) continue;
            const Quantity gap = target.target_position - position;
            const auto supplier = supplier_selector_->Select(target.item_id, gap, context);
            auto decision = order_optimizer_->Optimize(target.item_id, gap, supplier, context);
            if (decision) out.push_back(*decision);
        }
        return out;
    }
};

} // namespace inventorymanager
