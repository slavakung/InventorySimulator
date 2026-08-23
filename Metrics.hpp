#pragma once

#include <cmath>
#include <cstdint>
#include <memory>
#include <numeric>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "InventoryManager.hpp"

namespace inventorymanager::experiments {

struct SimulationStepRecord {
    int time = 0;
    InventorySnapshot inventory_before;
    InventorySnapshot inventory_after;
    DemandForecast forecast_before;
    DiscreteTimeInventoryManager::StepResult step;
    std::unordered_map<ItemId, Quantity> inventory_capacity;
    Quantity wasted_quantity = 0;
};

struct MetricValue { std::string name; double value = 0.0; std::string unit; };

class Metric {
public:
    virtual ~Metric() = default;
    [[nodiscard]] virtual std::string Name() const = 0;
    [[nodiscard]] virtual std::unique_ptr<Metric> Clone() const = 0;
    virtual void Reset() = 0;
    virtual void Observe(const SimulationStepRecord& record) = 0;
    [[nodiscard]] virtual MetricValue Result() const = 0;
};

class ProcurementCostMetric final : public Metric {
    double total_ = 0.0;
public:
    std::string Name() const override { return "procurement_cost"; }
    std::unique_ptr<Metric> Clone() const override { return std::make_unique<ProcurementCostMetric>(*this); }
    void Reset() override { total_ = 0.0; }
    void Observe(const SimulationStepRecord& r) override { total_ += r.step.procurement_cost; }
    MetricValue Result() const override { return {Name(), total_, "currency"}; }
};

class HoldingCostMetric final : public Metric {
    double rate_; double total_ = 0.0;
public:
    explicit HoldingCostMetric(double per_unit_period = 0.0) : rate_(per_unit_period) {}
    std::string Name() const override { return "holding_cost"; }
    std::unique_ptr<Metric> Clone() const override { return std::make_unique<HoldingCostMetric>(*this); }
    void Reset() override { total_ = 0.0; }
    void Observe(const SimulationStepRecord& r) override {
        for (const auto& [_, q] : r.inventory_after) total_ += rate_ * static_cast<double>(q);
    }
    MetricValue Result() const override { return {Name(), total_, "currency"}; }
};

class ServiceLevelMetric final : public Metric {
    uint64_t periods_ = 0, no_stockout_periods_ = 0;
public:
    std::string Name() const override { return "service_level"; }
    std::unique_ptr<Metric> Clone() const override { return std::make_unique<ServiceLevelMetric>(*this); }
    void Reset() override { periods_ = no_stockout_periods_ = 0; }
    void Observe(const SimulationStepRecord& r) override {
        ++periods_; bool ok = true; for (const auto& x : r.step.demand_results) ok &= (x.unfulfilled == 0);
        if (ok) ++no_stockout_periods_;
    }
    MetricValue Result() const override { return {Name(), periods_ ? double(no_stockout_periods_)/periods_ : 1.0, "ratio"}; }
};

class FillRateMetric final : public Metric {
    long double demand_ = 0, fulfilled_ = 0;
public:
    std::string Name() const override { return "fill_rate"; }
    std::unique_ptr<Metric> Clone() const override { return std::make_unique<FillRateMetric>(*this); }
    void Reset() override { demand_ = fulfilled_ = 0; }
    void Observe(const SimulationStepRecord& r) override { for (const auto& x:r.step.demand_results){demand_+=x.demand.quantity;fulfilled_+=x.fulfilled;} }
    MetricValue Result() const override { return {Name(), demand_ ? double(fulfilled_/demand_) : 1.0, "ratio"}; }
};

class StockoutMetric final : public Metric {
    uint64_t units_ = 0;
public:
    std::string Name() const override { return "stockout_units"; }
    std::unique_ptr<Metric> Clone() const override { return std::make_unique<StockoutMetric>(*this); }
    void Reset() override { units_=0; }
    void Observe(const SimulationStepRecord& r) override { for(const auto& x:r.step.demand_results) units_+=x.unfulfilled; }
    MetricValue Result() const override { return {Name(), double(units_), "units"}; }
};

class InventoryTurnsMetric final : public Metric {
    long double fulfilled_ = 0, inventory_sum_ = 0; uint64_t periods_ = 0;
public:
    std::string Name() const override { return "inventory_turns"; }
    std::unique_ptr<Metric> Clone() const override { return std::make_unique<InventoryTurnsMetric>(*this); }
    void Reset() override { fulfilled_=inventory_sum_=0; periods_=0; }
    void Observe(const SimulationStepRecord& r) override { ++periods_; for(auto& x:r.step.demand_results) fulfilled_+=x.fulfilled; for(auto& [_,q]:r.inventory_after) inventory_sum_+=q; }
    MetricValue Result() const override { const long double avg=periods_?inventory_sum_/periods_:0; return {Name(),avg?double(fulfilled_/avg):0.0,"turns"}; }
};

class BullwhipMetric final : public Metric {
    std::vector<double> demands_, orders_;
    static double Variance(const std::vector<double>& x){ if(x.size()<2)return 0; double m=std::accumulate(x.begin(),x.end(),0.0)/x.size(),s=0;for(double v:x)s+=(v-m)*(v-m);return s/(x.size()-1); }
public:
    std::string Name() const override { return "bullwhip_ratio"; }
    std::unique_ptr<Metric> Clone() const override { return std::make_unique<BullwhipMetric>(*this); }
    void Reset() override { demands_.clear();orders_.clear(); }
    void Observe(const SimulationStepRecord& r) override { double d=0,o=0;for(auto&x:r.step.demand_results)d+=x.demand.quantity;for(auto&x:r.step.placed_orders)o+=x.quantity;demands_.push_back(d);orders_.push_back(o); }
    MetricValue Result() const override { double vd=Variance(demands_);return {Name(),vd>0?Variance(orders_)/vd:0.0,"ratio"}; }
};

class ForecastBiasMetric final : public Metric {
    long double error_=0; uint64_t n_=0;
    static double Mean(const DemandDistribution& d){double m=0;for(size_t k=0;k<d.size();++k)m+=k*d[k];return m;}
public:
    std::string Name() const override { return "forecast_bias"; }
    std::unique_ptr<Metric> Clone() const override { return std::make_unique<ForecastBiasMetric>(*this); }
    void Reset() override {error_=0;n_=0;}
    void Observe(const SimulationStepRecord& r) override {for(auto& x:r.step.demand_results){auto it=r.forecast_before.find(x.demand.item_id);if(it!=r.forecast_before.end()&&!it->second.empty()){error_+=Mean(it->second.front())-x.demand.quantity;++n_;}}}
    MetricValue Result() const override{return{Name(),n_?double(error_/n_):0.0,"units"};}
};

class ForecastRMSEMetric final : public Metric {
    long double sq_=0; uint64_t n_=0;
    static double Mean(const DemandDistribution& d){double m=0;for(size_t k=0;k<d.size();++k)m+=k*d[k];return m;}
public:
    std::string Name() const override{return"forecast_rmse";}
    std::unique_ptr<Metric> Clone() const override{return std::make_unique<ForecastRMSEMetric>(*this);}
    void Reset() override{sq_=0;n_=0;}
    void Observe(const SimulationStepRecord&r) override{for(auto&x:r.step.demand_results){auto it=r.forecast_before.find(x.demand.item_id);if(it!=r.forecast_before.end()&&!it->second.empty()){double e=Mean(it->second.front())-x.demand.quantity;sq_+=e*e;++n_;}}}
    MetricValue Result() const override{return{Name(),n_?std::sqrt(double(sq_/n_)):0.0,"units"};}
};

class WasteMetric final : public Metric {
    uint64_t waste_=0;
public:
    std::string Name() const override{return"waste_units";}
    std::unique_ptr<Metric> Clone() const override{return std::make_unique<WasteMetric>(*this);}
    void Reset() override{waste_=0;}
    void Observe(const SimulationStepRecord&r) override{waste_+=r.wasted_quantity;}
    MetricValue Result() const override{return{Name(),double(waste_),"units"};}
};

} // namespace inventorymanager::experiments
