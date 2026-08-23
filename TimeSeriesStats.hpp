#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <memory>
#include <numeric>
#include <random>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Types.hpp"

namespace inventorymanager::timeseries {

enum class PerturbationMode { Absolute, Relative };

namespace detail {
inline double Perturb(double value, double amount, PerturbationMode mode) {
    return mode == PerturbationMode::Absolute ? value + amount : value * (1.0 + amount);
}
inline double PositivePerturb(double value, double amount, PerturbationMode mode,
                              double floor = 1e-12) {
    return std::max(floor, Perturb(value, amount, mode));
}
inline double ProbabilityPerturb(double value, double amount, PerturbationMode mode) {
    return std::clamp(Perturb(value, amount, mode), 0.0, 1.0);
}
inline uint64_t ToCount(double x) {
    if (!std::isfinite(x) || x <= 0.0) return 0;
    constexpr double max_count = static_cast<double>(std::numeric_limits<uint64_t>::max());
    return static_cast<uint64_t>(std::llround(std::min(x, max_count)));
}
inline void PushFrontLimited(std::deque<double>& values, double value, std::size_t limit) {
    values.push_front(value);
    while (values.size() > limit) values.pop_back();
}
inline double Dot(const std::vector<double>& coefficients, const std::deque<double>& history) {
    const std::size_t n = std::min(coefficients.size(), history.size());
    double result = 0.0;
    for (std::size_t i = 0; i < n; ++i) result += coefficients[i] * history[i];
    return result;
}
inline void ValidateFinite(const std::vector<double>& values, const char* name) {
    for (double value : values) {
        if (!std::isfinite(value)) throw std::invalid_argument(std::string(name) + " must be finite");
    }
}
} // namespace detail

class CountDistribution {
public:
    virtual ~CountDistribution() = default;
    [[nodiscard]] virtual uint64_t Sample(std::mt19937_64& rng) const = 0;
    [[nodiscard]] virtual std::vector<double> ForecastPmf(std::size_t max_k) const = 0;
    [[nodiscard]] virtual std::shared_ptr<const CountDistribution>
    Perturbed(double amount, PerturbationMode mode) const = 0;
};

class PoissonDistribution final : public CountDistribution {
    double lambda_ = 0.0;
public:
    explicit PoissonDistribution(double lambda) : lambda_(lambda) {
        if (!std::isfinite(lambda) || lambda < 0.0) throw std::invalid_argument("Poisson lambda must be nonnegative");
    }
    [[nodiscard]] double Lambda() const { return lambda_; }
    [[nodiscard]] uint64_t Sample(std::mt19937_64& rng) const override {
        std::poisson_distribution<uint64_t> dist(lambda_); return dist(rng);
    }
    [[nodiscard]] std::vector<double> ForecastPmf(std::size_t max_k) const override {
        std::vector<double> p(max_k + 1, 0.0);
        p[0] = std::exp(-lambda_);
        double sum = p[0];
        for (std::size_t k = 1; k <= max_k; ++k) { p[k] = p[k - 1] * lambda_ / static_cast<double>(k); sum += p[k]; }
        if (sum <= 0.0 || !std::isfinite(sum)) { p.assign(max_k + 1, 0.0); p[0] = 1.0; return p; }
        if (sum < 1.0) p.back() += 1.0 - sum;
        else if (std::abs(sum - 1.0) > 1e-12) for (double& x : p) x /= sum;
        return p;
    }
    [[nodiscard]] std::shared_ptr<const CountDistribution>
    Perturbed(double amount, PerturbationMode mode) const override {
        return std::make_shared<PoissonDistribution>(std::max(0.0, detail::Perturb(lambda_, amount, mode)));
    }
};

class UniformIntDistribution final : public CountDistribution {
    uint64_t min_ = 0, max_ = 0;
public:
    UniformIntDistribution(uint64_t min, uint64_t max) : min_(min), max_(max) {
        if (min > max) throw std::invalid_argument("uniform min must be <= max");
    }
    [[nodiscard]] uint64_t Sample(std::mt19937_64& rng) const override {
        std::uniform_int_distribution<uint64_t> dist(min_, max_); return dist(rng);
    }
    [[nodiscard]] std::vector<double> ForecastPmf(std::size_t max_k) const override {
        std::vector<double> p(max_k + 1, 0.0); const uint64_t support = max_ - min_ + 1;
        for (uint64_t k = min_;; ++k) {
            p[std::min<std::size_t>(static_cast<std::size_t>(k), max_k)] += 1.0 / static_cast<double>(support);
            if (k == max_ || k == std::numeric_limits<uint64_t>::max()) break;
        }
        return p;
    }
    [[nodiscard]] std::shared_ptr<const CountDistribution>
    Perturbed(double amount, PerturbationMode mode) const override {
        const double lo = std::max(0.0, detail::Perturb(static_cast<double>(min_), amount, mode));
        const double hi = std::max(lo, detail::Perturb(static_cast<double>(max_), amount, mode));
        return std::make_shared<UniformIntDistribution>(detail::ToCount(lo), detail::ToCount(hi));
    }
};

class GeometricDistribution final : public CountDistribution {
    double p_ = 1.0;
public:
    explicit GeometricDistribution(double p) : p_(p) {
        if (!std::isfinite(p) || p <= 0.0 || p > 1.0) throw std::invalid_argument("geometric p must satisfy 0 < p <= 1");
    }
    [[nodiscard]] uint64_t Sample(std::mt19937_64& rng) const override {
        std::geometric_distribution<uint64_t> dist(p_); return dist(rng);
    }
    [[nodiscard]] std::vector<double> ForecastPmf(std::size_t max_k) const override {
        std::vector<double> out(max_k + 1, 0.0); double remaining = 1.0;
        for (std::size_t k = 0; k < max_k; ++k) { out[k] = remaining * p_; remaining *= 1.0 - p_; }
        out[max_k] = remaining; return out;
    }
    [[nodiscard]] std::shared_ptr<const CountDistribution>
    Perturbed(double amount, PerturbationMode mode) const override {
        const double p = std::clamp(detail::Perturb(p_, amount, mode), 1e-12, 1.0);
        return std::make_shared<GeometricDistribution>(p);
    }
};

class NegativeBinomialDistribution final : public CountDistribution {
    double successes_ = 1.0, probability_ = 0.5;
public:
    NegativeBinomialDistribution(double successes, double probability)
        : successes_(successes), probability_(probability) {
        if (!std::isfinite(successes) || successes <= 0.0) throw std::invalid_argument("negative-binomial successes must be positive");
        if (!std::isfinite(probability) || probability <= 0.0 || probability > 1.0) throw std::invalid_argument("negative-binomial probability must be in (0,1]");
    }
    [[nodiscard]] uint64_t Sample(std::mt19937_64& rng) const override {
        std::gamma_distribution<double> gamma(successes_, (1.0 - probability_) / probability_);
        std::poisson_distribution<uint64_t> poisson(gamma(rng)); return poisson(rng);
    }
    [[nodiscard]] std::vector<double> ForecastPmf(std::size_t max_k) const override {
        std::vector<double> out(max_k + 1, 0.0);
        out[0] = std::pow(probability_, successes_); double sum = out[0];
        for (std::size_t k = 1; k <= max_k; ++k) {
            out[k] = out[k - 1] * (static_cast<double>(k - 1) + successes_) / static_cast<double>(k) * (1.0 - probability_);
            sum += out[k];
        }
        if (sum < 1.0) out.back() += 1.0 - sum;
        return out;
    }
    [[nodiscard]] std::shared_ptr<const CountDistribution>
    Perturbed(double amount, PerturbationMode mode) const override {
        return std::make_shared<NegativeBinomialDistribution>(
            detail::PositivePerturb(successes_, amount, mode),
            std::clamp(detail::Perturb(probability_, amount, mode), 1e-12, 1.0));
    }
};

class RealTimeSeriesModel {
public:
    virtual ~RealTimeSeriesModel() = default;
    [[nodiscard]] virtual double Next(int time, std::mt19937_64& rng) const = 0;
    virtual void Reset() const = 0;
    [[nodiscard]] virtual std::unique_ptr<RealTimeSeriesModel>
    Perturbed(double amount, PerturbationMode mode) const = 0;
};

class GaussianWhiteNoiseModel final : public RealTimeSeriesModel {
    double mean_, stddev_;
public:
    GaussianWhiteNoiseModel(double mean = 0.0, double stddev = 1.0) : mean_(mean), stddev_(stddev) {
        if (!std::isfinite(mean) || !std::isfinite(stddev) || stddev < 0.0) throw std::invalid_argument("invalid Gaussian white-noise parameters");
    }
    [[nodiscard]] double Next(int, std::mt19937_64& rng) const override { std::normal_distribution<double> d(mean_, stddev_); return d(rng); }
    void Reset() const override {}
    [[nodiscard]] std::unique_ptr<RealTimeSeriesModel> Perturbed(double a, PerturbationMode m) const override {
        return std::make_unique<GaussianWhiteNoiseModel>(detail::Perturb(mean_, a, m), std::max(0.0, detail::Perturb(stddev_, a, m)));
    }
};

class ARMAModel final : public RealTimeSeriesModel {
    double intercept_, innovation_stddev_;
    std::vector<double> ar_, ma_;
    mutable std::deque<double> values_, innovations_;
public:
    ARMAModel(std::vector<double> ar, std::vector<double> ma = {}, double intercept = 0.0,
              double innovation_stddev = 1.0)
        : intercept_(intercept), innovation_stddev_(innovation_stddev), ar_(std::move(ar)), ma_(std::move(ma)) {
        detail::ValidateFinite(ar_, "AR coefficients"); detail::ValidateFinite(ma_, "MA coefficients");
        if (!std::isfinite(intercept_) || !std::isfinite(innovation_stddev_) || innovation_stddev_ < 0.0) throw std::invalid_argument("invalid ARMA parameters");
    }
    [[nodiscard]] double Next(int, std::mt19937_64& rng) const override {
        std::normal_distribution<double> normal(0.0, innovation_stddev_); const double e = normal(rng);
        const double y = intercept_ + detail::Dot(ar_, values_) + e + detail::Dot(ma_, innovations_);
        detail::PushFrontLimited(values_, y, ar_.size()); detail::PushFrontLimited(innovations_, e, ma_.size()); return y;
    }
    void Reset() const override { values_.clear(); innovations_.clear(); }
    [[nodiscard]] std::unique_ptr<RealTimeSeriesModel> Perturbed(double a, PerturbationMode m) const override {
        auto ar = ar_, ma = ma_; for (double& v : ar) v = detail::Perturb(v, a, m); for (double& v : ma) v = detail::Perturb(v, a, m);
        return std::make_unique<ARMAModel>(std::move(ar), std::move(ma), detail::Perturb(intercept_, a, m), std::max(0.0, detail::Perturb(innovation_stddev_, a, m)));
    }
};

class ARIMAModel final : public RealTimeSeriesModel {
    ARMAModel differenced_;
    unsigned integration_order_;
    mutable std::vector<double> levels_;
public:
    ARIMAModel(std::vector<double> ar, unsigned d, std::vector<double> ma = {}, double drift = 0.0,
               double innovation_stddev = 1.0)
        : differenced_(std::move(ar), std::move(ma), drift, innovation_stddev), integration_order_(d), levels_(d, 0.0) {}
    [[nodiscard]] double Next(int time, std::mt19937_64& rng) const override {
        double value = differenced_.Next(time, rng);
        for (unsigned i = 0; i < integration_order_; ++i) { levels_[i] += value; value = levels_[i]; }
        return value;
    }
    void Reset() const override { differenced_.Reset(); std::fill(levels_.begin(), levels_.end(), 0.0); }
    [[nodiscard]] std::unique_ptr<RealTimeSeriesModel> Perturbed(double a, PerturbationMode m) const override {
        auto inner = differenced_.Perturbed(a, m); auto* arma = dynamic_cast<ARMAModel*>(inner.release());
        if (!arma) throw std::logic_error("ARIMA perturbation failed");
        // Preserve semantics by wrapping a perturbed ARMA through a lightweight adapter.
        class IntegratedAdapter final : public RealTimeSeriesModel {
            std::unique_ptr<RealTimeSeriesModel> inner_; unsigned d_; mutable std::vector<double> levels_;
        public:
            IntegratedAdapter(std::unique_ptr<RealTimeSeriesModel> inner, unsigned d) : inner_(std::move(inner)), d_(d), levels_(d, 0.0) {}
            double Next(int t, std::mt19937_64& r) const override { double v=inner_->Next(t,r); for(unsigned i=0;i<d_;++i){levels_[i]+=v;v=levels_[i];} return v; }
            void Reset() const override { inner_->Reset(); std::fill(levels_.begin(),levels_.end(),0.0); }
            std::unique_ptr<RealTimeSeriesModel> Perturbed(double x,PerturbationMode pm) const override { return std::make_unique<IntegratedAdapter>(inner_->Perturbed(x,pm),d_); }
        };
        return std::make_unique<IntegratedAdapter>(std::unique_ptr<RealTimeSeriesModel>(arma), integration_order_);
    }
};

class PeriodicARModel final : public RealTimeSeriesModel {
    std::vector<std::vector<double>> seasonal_ar_;
    std::vector<double> intercepts_, stddevs_;
    mutable std::deque<double> history_;
public:
    PeriodicARModel(std::vector<std::vector<double>> seasonal_ar, std::vector<double> intercepts,
                    std::vector<double> innovation_stddevs)
        : seasonal_ar_(std::move(seasonal_ar)), intercepts_(std::move(intercepts)), stddevs_(std::move(innovation_stddevs)) {
        if (seasonal_ar_.empty() || intercepts_.size()!=seasonal_ar_.size() || stddevs_.size()!=seasonal_ar_.size()) throw std::invalid_argument("periodic AR vectors must have equal nonzero period");
        for (const auto& v : seasonal_ar_) detail::ValidateFinite(v, "periodic AR coefficients");
        for (double s : stddevs_) if (!std::isfinite(s)||s<0.0) throw std::invalid_argument("periodic standard deviations must be nonnegative");
    }
    [[nodiscard]] double Next(int time, std::mt19937_64& rng) const override {
        const std::size_t season = static_cast<std::size_t>((time % static_cast<int>(seasonal_ar_.size()) + static_cast<int>(seasonal_ar_.size())) % static_cast<int>(seasonal_ar_.size()));
        std::normal_distribution<double> n(0.0,stddevs_[season]);
        const double y=intercepts_[season]+detail::Dot(seasonal_ar_[season],history_)+n(rng);
        std::size_t max_lag=0; for(const auto& a:seasonal_ar_) max_lag=std::max(max_lag,a.size()); detail::PushFrontLimited(history_,y,max_lag); return y;
    }
    void Reset() const override { history_.clear(); }
    [[nodiscard]] std::unique_ptr<RealTimeSeriesModel> Perturbed(double a,PerturbationMode m) const override {
        auto ar=seasonal_ar_; auto in=intercepts_; auto sd=stddevs_; for(auto& row:ar)for(double&v:row)v=detail::Perturb(v,a,m); for(double&v:in)v=detail::Perturb(v,a,m); for(double&v:sd)v=std::max(0.0,detail::Perturb(v,a,m));
        return std::make_unique<PeriodicARModel>(std::move(ar),std::move(in),std::move(sd));
    }
};

class GARCHModel final : public RealTimeSeriesModel {
    double mean_, omega_; std::vector<double> alpha_, beta_;
    mutable std::deque<double> squared_, variances_;
public:
    GARCHModel(double mean,double omega,std::vector<double> alpha,std::vector<double> beta)
        : mean_(mean),omega_(omega),alpha_(std::move(alpha)),beta_(std::move(beta)) {
        if(!std::isfinite(mean_)||!std::isfinite(omega_)||omega_<=0.0)throw std::invalid_argument("GARCH omega must be positive");
        for(double v:alpha_)if(v<0.0||!std::isfinite(v))throw std::invalid_argument("GARCH alpha must be nonnegative");
        for(double v:beta_)if(v<0.0||!std::isfinite(v))throw std::invalid_argument("GARCH beta must be nonnegative");
    }
    [[nodiscard]] double Next(int,std::mt19937_64& rng) const override {
        double var=omega_+detail::Dot(alpha_,squared_)+detail::Dot(beta_,variances_); var=std::max(var,1e-12);
        std::normal_distribution<double> n(0.0,1.0); const double e=std::sqrt(var)*n(rng);
        detail::PushFrontLimited(squared_,e*e,alpha_.size()); detail::PushFrontLimited(variances_,var,beta_.size()); return mean_+e;
    }
    void Reset() const override { squared_.clear();variances_.clear(); }
    [[nodiscard]] std::unique_ptr<RealTimeSeriesModel> Perturbed(double a,PerturbationMode m) const override {
        auto al=alpha_,be=beta_;for(double&v:al)v=std::max(0.0,detail::Perturb(v,a,m));for(double&v:be)v=std::max(0.0,detail::Perturb(v,a,m));
        return std::make_unique<GARCHModel>(detail::Perturb(mean_,a,m),detail::PositivePerturb(omega_,a,m),std::move(al),std::move(be));
    }
};

class EGARCHModel final : public RealTimeSeriesModel {
    double mean_, omega_, alpha_, beta_, gamma_;
    mutable double log_variance_=0.0, previous_z_=0.0;
public:
    EGARCHModel(double mean,double omega,double alpha,double beta,double gamma)
        :mean_(mean),omega_(omega),alpha_(alpha),beta_(beta),gamma_(gamma){
        if(!std::isfinite(mean_)||!std::isfinite(omega_)||!std::isfinite(alpha_)||!std::isfinite(beta_)||!std::isfinite(gamma_))throw std::invalid_argument("EGARCH parameters must be finite");
    }
    [[nodiscard]] double Next(int,std::mt19937_64& rng) const override {
        constexpr double expected_abs_z=0.7978845608028654;
        log_variance_=omega_+beta_*log_variance_+alpha_*(std::abs(previous_z_)-expected_abs_z)+gamma_*previous_z_;
        std::normal_distribution<double> n(0.0,1.0); previous_z_=n(rng); return mean_+std::exp(0.5*log_variance_)*previous_z_;
    }
    void Reset() const override {log_variance_=0.0;previous_z_=0.0;}
    [[nodiscard]] std::unique_ptr<RealTimeSeriesModel> Perturbed(double a,PerturbationMode m) const override {
        return std::make_unique<EGARCHModel>(detail::Perturb(mean_,a,m),detail::Perturb(omega_,a,m),detail::Perturb(alpha_,a,m),detail::Perturb(beta_,a,m),detail::Perturb(gamma_,a,m));
    }
};

class StochasticVolatilityModel final : public RealTimeSeriesModel {
    double mean_, log_variance_mean_, persistence_, volatility_of_volatility_;
    mutable double log_variance_;
public:
    StochasticVolatilityModel(double mean,double log_variance_mean,double persistence,double volatility_of_volatility)
        :mean_(mean),log_variance_mean_(log_variance_mean),persistence_(persistence),volatility_of_volatility_(volatility_of_volatility),log_variance_(log_variance_mean){
        if(!std::isfinite(mean_)||!std::isfinite(log_variance_mean_)||!std::isfinite(persistence_)||!std::isfinite(volatility_of_volatility_)||volatility_of_volatility_<0.0)throw std::invalid_argument("invalid stochastic-volatility parameters");
    }
    [[nodiscard]] double Next(int,std::mt19937_64& rng) const override {
        std::normal_distribution<double> n(0.0,1.0); log_variance_=log_variance_mean_+persistence_*(log_variance_-log_variance_mean_)+volatility_of_volatility_*n(rng); return mean_+std::exp(0.5*log_variance_)*n(rng);
    }
    void Reset() const override {log_variance_=log_variance_mean_;}
    [[nodiscard]] std::unique_ptr<RealTimeSeriesModel> Perturbed(double a,PerturbationMode m) const override {
        return std::make_unique<StochasticVolatilityModel>(detail::Perturb(mean_,a,m),detail::Perturb(log_variance_mean_,a,m),detail::Perturb(persistence_,a,m),std::max(0.0,detail::Perturb(volatility_of_volatility_,a,m)));
    }
};

class ThresholdARModel final : public RealTimeSeriesModel {
    double threshold_, low_intercept_, high_intercept_, stddev_;
    std::vector<double> low_ar_, high_ar_; mutable std::deque<double> history_;
public:
    ThresholdARModel(double threshold,std::vector<double> low_ar,std::vector<double> high_ar,double low_intercept=0.0,double high_intercept=0.0,double stddev=1.0)
        :threshold_(threshold),low_intercept_(low_intercept),high_intercept_(high_intercept),stddev_(stddev),low_ar_(std::move(low_ar)),high_ar_(std::move(high_ar)){
        if(stddev_<0.0||!std::isfinite(stddev_))throw std::invalid_argument("TAR stddev must be nonnegative");
    }
    [[nodiscard]] double Next(int,std::mt19937_64& rng) const override {
        const bool high=!history_.empty()&&history_.front()>threshold_; std::normal_distribution<double> n(0.0,stddev_);
        const double y=(high?high_intercept_:low_intercept_)+detail::Dot(high?high_ar_:low_ar_,history_)+n(rng);
        detail::PushFrontLimited(history_,y,std::max(low_ar_.size(),high_ar_.size()));return y;
    }
    void Reset() const override{history_.clear();}
    [[nodiscard]] std::unique_ptr<RealTimeSeriesModel> Perturbed(double a,PerturbationMode m) const override{
        auto lo=low_ar_,hi=high_ar_;for(double&v:lo)v=detail::Perturb(v,a,m);for(double&v:hi)v=detail::Perturb(v,a,m);
        return std::make_unique<ThresholdARModel>(detail::Perturb(threshold_,a,m),std::move(lo),std::move(hi),detail::Perturb(low_intercept_,a,m),detail::Perturb(high_intercept_,a,m),std::max(0.0,detail::Perturb(stddev_,a,m)));
    }
};

class MarkovSwitchingARModel final : public RealTimeSeriesModel {
public:
    struct Regime { double intercept=0.0; std::vector<double> ar; double stddev=1.0; };
private:
    std::vector<Regime> regimes_; std::vector<std::vector<double>> transition_; mutable std::size_t regime_=0; mutable std::deque<double> history_;
public:
    MarkovSwitchingARModel(std::vector<Regime> regimes,std::vector<std::vector<double>> transition,std::size_t initial_regime=0)
        :regimes_(std::move(regimes)),transition_(std::move(transition)),regime_(initial_regime){
        if(regimes_.empty()||transition_.size()!=regimes_.size()||initial_regime>=regimes_.size())throw std::invalid_argument("invalid Markov-switching dimensions");
        for(const auto&row:transition_){if(row.size()!=regimes_.size())throw std::invalid_argument("transition matrix must be square");double s=std::accumulate(row.begin(),row.end(),0.0);if(std::abs(s-1.0)>1e-9)throw std::invalid_argument("transition rows must sum to one");}
    }
    [[nodiscard]] double Next(int,std::mt19937_64& rng) const override{
        std::discrete_distribution<std::size_t> choose(transition_[regime_].begin(),transition_[regime_].end());regime_=choose(rng);const auto&r=regimes_[regime_];std::normal_distribution<double>n(0.0,r.stddev);double y=r.intercept+detail::Dot(r.ar,history_)+n(rng);std::size_t ml=0;for(const auto&x:regimes_)ml=std::max(ml,x.ar.size());detail::PushFrontLimited(history_,y,ml);return y;
    }
    void Reset() const override{regime_=0;history_.clear();}
    [[nodiscard]] std::unique_ptr<RealTimeSeriesModel> Perturbed(double a,PerturbationMode m) const override{
        auto r=regimes_;for(auto&x:r){x.intercept=detail::Perturb(x.intercept,a,m);x.stddev=std::max(0.0,detail::Perturb(x.stddev,a,m));for(double&v:x.ar)v=detail::Perturb(v,a,m);}auto tr=transition_;for(auto&row:tr){for(double&v:row)v=std::max(0.0,detail::Perturb(v,a,m));double s=std::accumulate(row.begin(),row.end(),0.0);if(s<=0.0)row.assign(row.size(),1.0/row.size());else for(double&v:row)v/=s;}return std::make_unique<MarkovSwitchingARModel>(std::move(r),std::move(tr),0);
    }
};

class ARFIMAModel final : public RealTimeSeriesModel {
    ARMAModel short_memory_; double d_; std::size_t truncation_; mutable std::deque<double> shocks_; std::vector<double> weights_;
    void BuildWeights(){weights_.assign(truncation_,0.0);if(truncation_==0)return;weights_[0]=1.0;for(std::size_t k=1;k<truncation_;++k)weights_[k]=weights_[k-1]*(static_cast<double>(k-1)+d_)/static_cast<double>(k);}
public:
    ARFIMAModel(std::vector<double> ar,double d,std::vector<double> ma={},double intercept=0.0,double innovation_stddev=1.0,std::size_t truncation=256)
        :short_memory_(std::move(ar),std::move(ma),intercept,innovation_stddev),d_(d),truncation_(truncation){if(!std::isfinite(d_)||d_<=-0.5||d_>=0.5)throw std::invalid_argument("ARFIMA d should lie in (-0.5,0.5)");BuildWeights();}
    [[nodiscard]] double Next(int t,std::mt19937_64& rng) const override{double x=short_memory_.Next(t,rng);detail::PushFrontLimited(shocks_,x,truncation_);double y=0.0;for(std::size_t i=0;i<shocks_.size();++i)y+=weights_[i]*shocks_[i];return y;}
    void Reset() const override{short_memory_.Reset();shocks_.clear();}
    [[nodiscard]] std::unique_ptr<RealTimeSeriesModel> Perturbed(double a,PerturbationMode m) const override{auto inner=short_memory_.Perturbed(a,m);class FractionalAdapter final:public RealTimeSeriesModel{std::unique_ptr<RealTimeSeriesModel>in_;double d_;std::size_t n_;mutable std::deque<double>h_;std::vector<double>w_;public:FractionalAdapter(std::unique_ptr<RealTimeSeriesModel>in,double d,std::size_t n):in_(std::move(in)),d_(d),n_(n),w_(n){if(n){w_[0]=1;for(std::size_t k=1;k<n;++k)w_[k]=w_[k-1]*(static_cast<double>(k-1)+d_)/static_cast<double>(k);}}double Next(int t,std::mt19937_64&r)const override{double x=in_->Next(t,r);detail::PushFrontLimited(h_,x,n_);double y=0;for(std::size_t i=0;i<h_.size();++i)y+=w_[i]*h_[i];return y;}void Reset()const override{in_->Reset();h_.clear();}std::unique_ptr<RealTimeSeriesModel>Perturbed(double x,PerturbationMode pm)const override{return std::make_unique<FractionalAdapter>(in_->Perturbed(x,pm),std::clamp(detail::Perturb(d_,x,pm),-0.499,0.499),n_);}};return std::make_unique<FractionalAdapter>(std::move(inner),std::clamp(detail::Perturb(d_,a,m),-0.499,0.499),truncation_);}
};

class CountModel {
public:
    virtual ~CountModel() = default;
    [[nodiscard]] virtual uint64_t Next(ItemId item_id,int time,std::mt19937_64& rng) const = 0;
    virtual void Reset() const {}
    [[nodiscard]] virtual std::unique_ptr<CountModel> Perturbed(double,PerturbationMode) const { throw std::logic_error("perturbation not supported by this count model"); }
};
using DemandModel=CountModel;

class FunctionalCountModel final:public CountModel{
    std::function<uint64_t(ItemId,int,std::mt19937_64&)>sampler_;
public:
    explicit FunctionalCountModel(std::function<uint64_t(ItemId,int,std::mt19937_64&)>s):sampler_(std::move(s)){if(!sampler_)throw std::invalid_argument("sampler must not be empty");}
    [[nodiscard]] uint64_t Next(ItemId i,int t,std::mt19937_64&r)const override{return sampler_(i,t,r);}
};

class IndependentDistributionCountModel final:public CountModel{
    std::unordered_map<ItemId,std::shared_ptr<const CountDistribution>> distributions_;
public:
    IndependentDistributionCountModel()=default;
    explicit IndependentDistributionCountModel(std::unordered_map<ItemId,std::shared_ptr<const CountDistribution>>d):distributions_(std::move(d)){}
    void SetDistribution(ItemId id,std::shared_ptr<const CountDistribution>d){if(!d)throw std::invalid_argument("distribution must not be null");distributions_[id]=std::move(d);}
    [[nodiscard]] uint64_t Next(ItemId id,int,std::mt19937_64&r)const override{auto it=distributions_.find(id);if(it==distributions_.end()||!it->second)throw std::invalid_argument("missing demand distribution for item");return it->second->Sample(r);}
    [[nodiscard]] std::unique_ptr<CountModel> Perturbed(double a,PerturbationMode m)const override{auto out=std::make_unique<IndependentDistributionCountModel>();for(const auto&[id,d]:distributions_)out->SetDistribution(id,d->Perturbed(a,m));return out;}
};

class RealToCountModel final:public CountModel{
    std::unordered_map<ItemId,std::unique_ptr<RealTimeSeriesModel>> models_;
    double offset_; bool exponential_link_;
public:
    explicit RealToCountModel(double offset=0.0,bool exponential_link=false):offset_(offset),exponential_link_(exponential_link){}
    void SetModel(ItemId id,std::unique_ptr<RealTimeSeriesModel>m){if(!m)throw std::invalid_argument("real model must not be null");models_[id]=std::move(m);}
    [[nodiscard]] uint64_t Next(ItemId id,int t,std::mt19937_64&r)const override{auto it=models_.find(id);if(it==models_.end())throw std::invalid_argument("missing real time-series model for item");double x=it->second->Next(t,r);if(exponential_link_)x=std::exp(std::min(700.0,x));return detail::ToCount(x+offset_);}
    void Reset()const override{for(const auto&[_,m]:models_)m->Reset();}
    [[nodiscard]] std::unique_ptr<CountModel>Perturbed(double a,PerturbationMode m)const override{auto out=std::make_unique<RealToCountModel>(detail::Perturb(offset_,a,m),exponential_link_);for(const auto&[id,model]:models_)out->SetModel(id,model->Perturbed(a,m));return out;}
};

class INAR1Model final:public CountModel{
    struct State{uint64_t last=0;}; double alpha_; std::shared_ptr<const CountDistribution> innovations_; mutable std::unordered_map<ItemId,State> state_;
public:
    INAR1Model(double alpha,std::shared_ptr<const CountDistribution>innovations):alpha_(alpha),innovations_(std::move(innovations)){if(!innovations_)throw std::invalid_argument("INAR innovations must not be null");if(alpha_<0.0||alpha_>1.0)throw std::invalid_argument("INAR alpha must be in [0,1]");}
    [[nodiscard]] uint64_t Next(ItemId id,int,std::mt19937_64&r)const override{auto&s=state_[id];std::binomial_distribution<uint64_t>b(s.last,alpha_);s.last=b(r)+innovations_->Sample(r);return s.last;}
    void Reset()const override{state_.clear();}
    [[nodiscard]] std::unique_ptr<CountModel>Perturbed(double a,PerturbationMode m)const override{return std::make_unique<INAR1Model>(detail::ProbabilityPerturb(alpha_,a,m),innovations_->Perturbed(a,m));}
};

class INGARCH11Model final:public CountModel{
    struct State{uint64_t last_count=0;double last_mean=0.0;};double omega_,alpha_,beta_;mutable std::unordered_map<ItemId,State>state_;
public:
    INGARCH11Model(double omega,double alpha,double beta):omega_(omega),alpha_(alpha),beta_(beta){if(omega_<=0.0||alpha_<0.0||beta_<0.0)throw std::invalid_argument("INGARCH parameters require omega>0 and alpha,beta>=0");}
    [[nodiscard]] uint64_t Next(ItemId id,int,std::mt19937_64&r)const override{auto&s=state_[id];double mean=omega_+alpha_*static_cast<double>(s.last_count)+beta_*s.last_mean;mean=std::max(mean,0.0);std::poisson_distribution<uint64_t>p(mean);s.last_count=p(r);s.last_mean=mean;return s.last_count;}
    void Reset()const override{state_.clear();}
    [[nodiscard]] std::unique_ptr<CountModel>Perturbed(double a,PerturbationMode m)const override{return std::make_unique<INGARCH11Model>(detail::PositivePerturb(omega_,a,m),std::max(0.0,detail::Perturb(alpha_,a,m)),std::max(0.0,detail::Perturb(beta_,a,m)));}
};

using IndependentPoissonCount=IndependentDistributionCountModel;
using IndependentPoissonDemand=IndependentDistributionCountModel;
using IndependentUniformDemand=IndependentDistributionCountModel;

} // namespace inventorymanager::timeseries
