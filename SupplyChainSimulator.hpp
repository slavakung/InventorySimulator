#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "InventoryManager.hpp"
#include "TimeSeriesStats.hpp"
#include "Types.hpp"

namespace inventorymanager {

class RandomDiscreteSimulator {
public:
    using InventoryMap = std::unordered_map<ItemId, Quantity>;
    using DemandModel = timeseries::DemandModel;

    struct DemandStep {
        int time = 0;
        std::vector<Demand> demands;
    };

protected:
    std::mt19937_64 rng_;
    ItemCatalog catalog_;
    std::vector<ItemId> item_ids_;
    std::vector<std::string> item_names_;
    InventoryMap initial_inventory_;
    std::unique_ptr<DemandModel> demand_model_;
    int current_time_ = 0;
    int forecast_horizon_ = 5;

    RandomDiscreteSimulator(std::vector<std::string> item_names,
                            std::unique_ptr<DemandModel> demand_model,
                            int forecast_horizon,
                            std::optional<uint64_t> seed)
        : rng_(MakeSeed(seed)), item_names_(std::move(item_names)),
          demand_model_(std::move(demand_model)), forecast_horizon_(forecast_horizon) {
        if (item_names_.empty()) throw std::invalid_argument("item_names must not be empty");
        if (!demand_model_) throw std::invalid_argument("demand_model must not be null");
        if (forecast_horizon_ <= 0) throw std::invalid_argument("forecast_horizon must be positive");
        EnsureUniqueItemNames();
        for (const auto& name : item_names_) item_ids_.push_back(catalog_.Register(name));
    }

public:
    virtual ~RandomDiscreteSimulator() = default;

    [[nodiscard]] const ItemCatalog& Catalog() const { return catalog_; }
    [[nodiscard]] const std::vector<ItemId>& ItemIds() const { return item_ids_; }
    [[nodiscard]] const std::vector<std::string>& ItemNames() const { return item_names_; }
    [[nodiscard]] const InventoryMap& InitialInventory() const { return initial_inventory_; }
    [[nodiscard]] int CurrentTime() const { return current_time_; }
    [[nodiscard]] int ForecastHorizon() const { return forecast_horizon_; }

    void SetDemandModel(std::unique_ptr<DemandModel> model) {
        if (!model) throw std::invalid_argument("demand model must not be null");
        demand_model_ = std::move(model);
    }

    void ResetTime(int time = 0) {
        if (time < 0) throw std::invalid_argument("time must be nonnegative");
        current_time_ = time;
    }

    [[nodiscard]] DemandStep GenerateNextDemandStep() {
        DemandStep step;
        step.time = current_time_;
        step.demands.reserve(item_ids_.size());
        for (ItemId item_id : item_ids_) {
            step.demands.push_back(Demand{item_id, demand_model_->Next(item_id, current_time_, rng_), current_time_});
        }
        ++current_time_;
        return step;
    }

    [[nodiscard]] std::vector<DemandStep> GenerateDemandTrajectory(int periods) {
        if (periods < 0) throw std::invalid_argument("periods must be nonnegative");
        std::vector<DemandStep> trajectory;
        trajectory.reserve(static_cast<std::size_t>(periods));
        for (int i = 0; i < periods; ++i) trajectory.push_back(GenerateNextDemandStep());
        return trajectory;
    }

    [[nodiscard]] virtual DiscreteTimeInventoryManager MakeManager() const = 0;

protected:
    static uint64_t MakeSeed(const std::optional<uint64_t>& seed) {
        if (seed) return *seed;
        std::random_device rd;
        return (static_cast<uint64_t>(rd()) << 32U) ^ static_cast<uint64_t>(rd());
    }

    static std::string RandomName(std::size_t min_len, std::size_t max_len, std::mt19937_64& rng) {
        static constexpr char alphabet[] = "abcdefghijklmnopqrstuvwxyz";
        std::uniform_int_distribution<std::size_t> len_dist(min_len, max_len);
        std::uniform_int_distribution<std::size_t> char_dist(0, 25);
        std::string name;
        const std::size_t len = len_dist(rng);
        name.reserve(len);
        for (std::size_t i = 0; i < len; ++i) name.push_back(alphabet[char_dist(rng)]);
        return name;
    }

    static std::vector<std::string> GenerateRandomItemNames(std::size_t n, std::size_t min_len,
                                                             std::size_t max_len, std::mt19937_64& rng) {
        if (min_len == 0 || min_len > max_len) throw std::invalid_argument("invalid random name length range");
        std::unordered_set<std::string> seen;
        std::vector<std::string> names;
        while (names.size() < n) {
            std::string name = RandomName(min_len, max_len, rng);
            if (seen.insert(name).second) names.push_back(std::move(name));
        }
        return names;
    }

    void EnsureUniqueItemNames() const {
        std::unordered_set<std::string> seen;
        for (const auto& item : item_names_) {
            if (item.empty()) throw std::invalid_argument("item names must not be empty");
            if (!seen.insert(item).second) throw std::invalid_argument("item names must be unique");
        }
    }
};

class RandomSupplyChainSimulator {
public:
    using DistributionPtr = std::shared_ptr<const timeseries::CountDistribution>;

    struct Config {
        std::vector<std::string> item_names;
        std::unordered_map<std::string, DistributionPtr> true_demand;
        std::unordered_map<std::string, std::vector<DemandDistribution>> forecast;
        std::unordered_map<std::string, DistributionPtr> initial_inventory;
        std::unordered_map<std::string, DistributionPtr> lead_time;
        std::unordered_map<std::string, std::shared_ptr<const CostF>> costs;
        std::unordered_map<std::string, double> supplier_acceptance_probability;
        SupplierId supplier_id = 1;
        int forecast_horizon = 5;
        std::size_t min_name_length = 2;
        std::size_t max_name_length = 5;
        std::optional<uint64_t> seed = std::nullopt;
    };

private:
    Config config_;
    std::mt19937_64 rng_;
    ItemCatalog catalog_;
    std::vector<ItemId> item_ids_;
    std::unordered_map<ItemId, DistributionPtr> true_demand_by_id_;
    std::unordered_map<ItemId, std::vector<DemandDistribution>> forecast_by_id_;
    std::unordered_map<ItemId, DistributionPtr> initial_inventory_by_id_;
    std::unordered_map<ItemId, DistributionPtr> lead_time_by_id_;
    std::unordered_map<ItemId, std::shared_ptr<const CostF>> costs_by_id_;
    std::unordered_map<ItemId, double> acceptance_by_id_;
    timeseries::IndependentDistributionCountModel true_demand_model_;

public:
    explicit RandomSupplyChainSimulator(Config config)
        : config_(PrepareConfig(std::move(config))), rng_(MakeSeed(config_.seed)) {
        for (const auto& name : config_.item_names) {
            const ItemId id = catalog_.Register(name);
            item_ids_.push_back(id);
            true_demand_by_id_[id] = config_.true_demand.at(name);
            forecast_by_id_[id] = config_.forecast.at(name);
            initial_inventory_by_id_[id] = config_.initial_inventory.at(name);
            lead_time_by_id_[id] = config_.lead_time.at(name);
            costs_by_id_[id] = config_.costs.at(name);
            acceptance_by_id_[id] = config_.supplier_acceptance_probability.at(name);
            true_demand_model_.SetDistribution(id, true_demand_by_id_[id]);
        }
    }

    [[nodiscard]] const ItemCatalog& Catalog() const { return catalog_; }
    [[nodiscard]] const std::vector<ItemId>& ItemIds() const { return item_ids_; }
    [[nodiscard]] const Config& GetConfig() const { return config_; }

    [[nodiscard]] DiscreteTimeInventoryManager MakeManager() {
        DiscreteTimeInventoryManager manager(config_.forecast_horizon, config_.seed);
        manager.AddSupplier(config_.supplier_id, Supplier{config_.supplier_id, "default-supplier"});
        for (ItemId id : item_ids_) {
            const ItemId manager_id = manager.AddItemType(catalog_.Name(id));
            if (manager_id != id) throw std::logic_error("item catalog id mismatch");
            manager.Inventory().AddItem(id, initial_inventory_by_id_.at(id)->Sample(rng_));
            const uint32_t lead = static_cast<uint32_t>(
                std::max<Quantity>(1, lead_time_by_id_.at(id)->Sample(rng_)));
            manager.AddSupplierItem(id, config_.supplier_id, lead, costs_by_id_.at(id), acceptance_by_id_.at(id));
            manager.SetForecast(id, forecast_by_id_.at(id));
        }
        return manager;
    }

    [[nodiscard]] std::vector<Demand> GenerateRealDemandStep(int time) {
        std::vector<Demand> demands;
        demands.reserve(item_ids_.size());
        for (ItemId id : item_ids_) demands.push_back(Demand{id, true_demand_model_.Next(id, time, rng_), time});
        return demands;
    }

    [[nodiscard]] DiscreteTimeInventoryManager::ForecastFilter MakeNaiveRollingFilter() const {
        return [](ItemId, const std::vector<DemandDistribution>& old_forecast,
                  const std::vector<DemandResult>&, int) { return old_forecast.back(); };
    }

private:
    static Config PrepareConfig(Config config) {
        if (config.item_names.empty()) throw std::invalid_argument("item_names must not be empty");
        if (config.forecast_horizon <= 0) throw std::invalid_argument("forecast_horizon must be positive");
        std::unordered_set<std::string> seen;
        for (const auto& item : config.item_names) {
            if (item.empty()) throw std::invalid_argument("item names must not be empty");
            if (!seen.insert(item).second) throw std::invalid_argument("item names must be unique");
            if (config.true_demand.find(item) == config.true_demand.end()) {
                config.true_demand[item] = std::make_shared<timeseries::PoissonDistribution>(5.0);
            }
            if (config.initial_inventory.find(item) == config.initial_inventory.end()) {
                config.initial_inventory[item] = std::make_shared<timeseries::PoissonDistribution>(20.0);
            }
            if (config.lead_time.find(item) == config.lead_time.end()) {
                config.lead_time[item] = std::make_shared<timeseries::PoissonDistribution>(2.0);
            }
            if (config.costs.find(item) == config.costs.end()) {
                config.costs[item] = std::make_shared<LinearAffineCostQ>(5.0, 1.0);
            }
            if (config.supplier_acceptance_probability.find(item) == config.supplier_acceptance_probability.end()) {
                config.supplier_acceptance_probability[item] = 1.0;
            } else {
                const double p = config.supplier_acceptance_probability[item];
                if (p < 0.0 || p > 1.0) {
                    throw std::invalid_argument("supplier acceptance probabilities must be in [0, 1]");
                }
            }
            if (config.forecast.find(item) == config.forecast.end()) {
                config.forecast[item] = RepeatForecast(config.true_demand[item], config.forecast_horizon);
            } else if (static_cast<int>(config.forecast[item].size()) != config.forecast_horizon) {
                throw std::invalid_argument("forecast length must equal forecast_horizon for every item");
            }
        }
        return config;
    }

    static uint64_t MakeSeed(const std::optional<uint64_t>& seed) {
        if (seed) return *seed;
        std::random_device rd;
        return (static_cast<uint64_t>(rd()) << 32U) ^ static_cast<uint64_t>(rd());
    }

    [[nodiscard]] static std::vector<DemandDistribution> RepeatForecast(const DistributionPtr& distribution, int horizon) {
        if (!distribution) throw std::invalid_argument("forecast distribution must not be null");
        const std::size_t max_k = 64;
        std::vector<DemandDistribution> forecast;
        forecast.reserve(static_cast<std::size_t>(horizon));
        for (int t = 0; t < horizon; ++t) forecast.push_back(distribution->ForecastPmf(max_k));
        return forecast;
    }
};

class RandomDistributionDiscreteSimulator : public RandomDiscreteSimulator {
public:
    using DistributionPtr = std::shared_ptr<const timeseries::CountDistribution>;

    struct Config {
        uint16_t num_items = 10;
        std::vector<std::string> item_names;
        std::vector<DistributionPtr> initial_inventory_distributions;
        std::vector<DistributionPtr> demand_distributions;
        std::vector<std::vector<DemandDistribution>> forecasts;
        int forecast_horizon = 5;
        std::size_t min_name_length = 2;
        std::size_t max_name_length = 5;
        std::optional<uint64_t> seed = std::nullopt;
    };

private:
    Config config_;

public:
    RandomDistributionDiscreteSimulator() : RandomDistributionDiscreteSimulator(Config{}) {}
    explicit RandomDistributionDiscreteSimulator(Config config)
        : RandomDistributionDiscreteSimulator(PrepareConfig(std::move(config)), PrivateTag{}) {}

    [[nodiscard]] DiscreteTimeInventoryManager MakeManager() const override {
        DiscreteTimeInventoryManager manager(config_.forecast_horizon);
        for (std::size_t i = 0; i < item_ids_.size(); ++i) {
            const ItemId id = item_ids_[i];
            const ItemId manager_id = manager.AddItemType(item_names_[i]);
            if (manager_id != id) throw std::logic_error("item catalog id mismatch");
            manager.Inventory().AddItem(id, initial_inventory_.at(id));
            manager.SetForecast(id, config_.forecasts[i]);
        }
        return manager;
    }

private:
    struct PrivateTag {};

    RandomDistributionDiscreteSimulator(Config prepared, PrivateTag)
        : RandomDiscreteSimulator(prepared.item_names, MakeDemandModel(prepared),
                                  prepared.forecast_horizon, prepared.seed),
          config_(std::move(prepared)) {
        GenerateInitialInventory();
    }

    static Config PrepareConfig(Config config) {
        if (!config.item_names.empty()) {
            if (config.item_names.size() > std::numeric_limits<uint16_t>::max()) {
                throw std::invalid_argument("too many item names");
            }
            config.num_items = static_cast<uint16_t>(config.item_names.size());
        } else {
            std::mt19937_64 rng(MakeSeed(config.seed));
            config.item_names = GenerateRandomItemNames(config.num_items, config.min_name_length,
                                                        config.max_name_length, rng);
        }
        if (config.num_items == 0) throw std::invalid_argument("num_items must be positive");
        if (config.forecast_horizon <= 0) throw std::invalid_argument("forecast_horizon must be positive");
        if (config.initial_inventory_distributions.empty()) {
            config.initial_inventory_distributions.assign(config.num_items,
                std::make_shared<timeseries::PoissonDistribution>(20.0));
        }
        if (config.demand_distributions.empty()) {
            config.demand_distributions.assign(config.num_items,
                std::make_shared<timeseries::PoissonDistribution>(5.0));
        }
        if (config.forecasts.empty()) {
            config.forecasts.reserve(config.num_items);
            for (const auto& dist : config.demand_distributions) {
                config.forecasts.push_back(RepeatForecast(dist, config.forecast_horizon));
            }
        }
        ValidateConfig(config);
        return config;
    }

    static void ValidateConfig(const Config& config) {
        if (config.item_names.size() != config.num_items ||
            config.initial_inventory_distributions.size() != config.num_items ||
            config.demand_distributions.size() != config.num_items ||
            config.forecasts.size() != config.num_items) {
            throw std::invalid_argument("all per-item vectors must have exactly num_items entries");
        }
        std::unordered_set<std::string> seen;
        for (const auto& item : config.item_names) {
            if (item.empty()) throw std::invalid_argument("item names must not be empty");
            if (!seen.insert(item).second) throw std::invalid_argument("item names must be unique");
        }
        for (std::size_t i = 0; i < config.num_items; ++i) {
            if (!config.initial_inventory_distributions[i] || !config.demand_distributions[i]) {
                throw std::invalid_argument("distributions must not be null");
            }
            if (static_cast<int>(config.forecasts[i].size()) != config.forecast_horizon) {
                throw std::invalid_argument("each forecast must equal forecast_horizon");
            }
        }
    }

    static std::unique_ptr<DemandModel> MakeDemandModel(const Config& config) {
        auto model = std::make_unique<timeseries::IndependentDistributionCountModel>();
        for (std::size_t i = 0; i < config.item_names.size(); ++i) {
            model->SetDistribution(static_cast<ItemId>(i + 1), config.demand_distributions[i]);
        }
        return model;
    }

    void GenerateInitialInventory() {
        initial_inventory_.clear();
        for (std::size_t i = 0; i < item_ids_.size(); ++i) {
            initial_inventory_[item_ids_[i]] = config_.initial_inventory_distributions[i]->Sample(rng_);
        }
    }

    [[nodiscard]] static std::vector<DemandDistribution> RepeatForecast(const DistributionPtr& distribution, int horizon) {
        if (!distribution) throw std::invalid_argument("forecast distribution must not be null");
        const std::size_t max_k = 64;
        std::vector<DemandDistribution> forecast;
        forecast.reserve(static_cast<std::size_t>(horizon));
        for (int t = 0; t < horizon; ++t) forecast.push_back(distribution->ForecastPmf(max_k));
        return forecast;
    }
};

class RandomPoissonDiscreteSimulator final : public RandomDistributionDiscreteSimulator {
public:
    using RandomDistributionDiscreteSimulator::RandomDistributionDiscreteSimulator;
};

} // namespace inventorymanager
