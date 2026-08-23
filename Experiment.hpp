#pragma once

#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Metrics.hpp"

namespace inventorymanager::experiments {

struct ExperimentResult {
    std::string experiment_name;
    std::unordered_map<std::string, std::string> dimensions;
    std::vector<MetricValue> metrics;
};

class Experiment {
public:
    virtual ~Experiment() = default;
    [[nodiscard]] virtual std::string Name() const = 0;
    [[nodiscard]] virtual ExperimentResult Run() = 0;
};

using ExperimentBody = std::function<std::vector<SimulationStepRecord>()>;

class MetricExperiment : public Experiment {
    std::string name_;
    ExperimentBody body_;
    std::vector<std::unique_ptr<Metric>> metrics_;
    std::unordered_map<std::string,std::string> dimensions_;
public:
    MetricExperiment(std::string name, ExperimentBody body,
                     std::vector<std::unique_ptr<Metric>> metrics,
                     std::unordered_map<std::string,std::string> dimensions = {})
        : name_(std::move(name)), body_(std::move(body)), metrics_(std::move(metrics)),
          dimensions_(std::move(dimensions)) {
        if (!body_) throw std::invalid_argument("experiment body must not be empty");
    }
    std::string Name() const override { return name_; }
    ExperimentResult Run() override {
        for (auto& metric : metrics_) metric->Reset();
        for (const auto& record : body_()) for (auto& metric : metrics_) metric->Observe(record);
        ExperimentResult out{name_, dimensions_, {}};
        for (const auto& metric : metrics_) out.metrics.push_back(metric->Result());
        return out;
    }
};

#define INVENTORY_DECLARE_EXPERIMENT(NAME) \
class NAME final : public MetricExperiment { \
public: using MetricExperiment::MetricExperiment; \
};

INVENTORY_DECLARE_EXPERIMENT(InventoryPolicyComparisonExperiment)
INVENTORY_DECLARE_EXPERIMENT(ForecastPerturbationExperiment)
INVENTORY_DECLARE_EXPERIMENT(SupplierFailureExperiment)
INVENTORY_DECLARE_EXPERIMENT(CapacityExperiment)
INVENTORY_DECLARE_EXPERIMENT(LeadTimeExperiment)
INVENTORY_DECLARE_EXPERIMENT(BullwhipExperiment)
#undef INVENTORY_DECLARE_EXPERIMENT

class ExperimentRunner {
    std::vector<std::unique_ptr<Experiment>> experiments_;
public:
    void Add(std::unique_ptr<Experiment> experiment) {
        if (!experiment) throw std::invalid_argument("experiment must not be null");
        experiments_.push_back(std::move(experiment));
    }
    [[nodiscard]] std::vector<ExperimentResult> RunAll() {
        std::vector<ExperimentResult> out;
        out.reserve(experiments_.size());
        for (auto& experiment : experiments_) out.push_back(experiment->Run());
        return out;
    }
    [[nodiscard]] std::size_t Size() const { return experiments_.size(); }
};

inline std::vector<std::unique_ptr<Metric>> StandardMetrics(double holding_cost = 0.0) {
    std::vector<std::unique_ptr<Metric>> out;
    out.push_back(std::make_unique<HoldingCostMetric>(holding_cost));
    out.push_back(std::make_unique<ProcurementCostMetric>());
    out.push_back(std::make_unique<ServiceLevelMetric>());
    out.push_back(std::make_unique<FillRateMetric>());
    out.push_back(std::make_unique<InventoryTurnsMetric>());
    out.push_back(std::make_unique<BullwhipMetric>());
    out.push_back(std::make_unique<ForecastBiasMetric>());
    out.push_back(std::make_unique<ForecastRMSEMetric>());
    out.push_back(std::make_unique<WasteMetric>());
    out.push_back(std::make_unique<StockoutMetric>());
    return out;
}

} // namespace inventorymanager::experiments
