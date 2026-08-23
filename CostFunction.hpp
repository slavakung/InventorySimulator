#pragma once

#include <cstdint>

namespace inventorymanager {

class CostF {
public:
    virtual ~CostF() = default;
    [[nodiscard]] virtual double operator()(uint64_t quantity, int time) const = 0;
};

class LinearAffineCostQ final : public CostF {
private:
    double fixed_ = 0.0;
    double per_unit_ = 0.0;

public:
    LinearAffineCostQ(double fixed, double per_unit)
        : fixed_(fixed), per_unit_(per_unit) {}

    [[nodiscard]] double operator()(uint64_t quantity, int) const override {
        return fixed_ + per_unit_ * static_cast<double>(quantity);
    }
};

class LinearAffineCostQT final : public CostF {
private:
    double fixed_ = 0.0;
    double per_unit_ = 0.0;

public:
    LinearAffineCostQT(double fixed, double per_unit)
        : fixed_(fixed), per_unit_(per_unit) {}

    [[nodiscard]] double operator()(uint64_t quantity, int time) const override {
        return static_cast<double>(time) *
               (fixed_ + per_unit_ * static_cast<double>(quantity));
    }
};

class BilinearCostQT final : public CostF {
private:
    double c0_ = 0.0;
    double c_time_ = 0.0;
    double c_quantity_ = 0.0;
    double c_time_quantity_ = 0.0;

public:
    BilinearCostQT(double c0, double c_time, double c_quantity, double c_time_quantity)
        : c0_(c0),
          c_time_(c_time),
          c_quantity_(c_quantity),
          c_time_quantity_(c_time_quantity) {}

    [[nodiscard]] double operator()(uint64_t quantity, int time) const override {
        const double q = static_cast<double>(quantity);
        const double t = static_cast<double>(time);
        return c0_ + c_time_ * t + c_quantity_ * q + c_time_quantity_ * t * q;
    }
};

} // namespace inventorymanager
