#include "sphorex/climate/climate.hpp"
#include "detail.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace sphorex::climate {

namespace {

using detail::kSecondsPerDay;
using detail::kWaterHeatCapacity;
constexpr detail::Require require{"climate"};

std::size_t index(int i) { return static_cast<std::size_t>(i); }

}  // namespace

void detail::check_climate_params(const Require& require, const ClimateParams& p) {
    require(p.steps_per_year >= 8 && p.steps_per_year <= 100'000, "steps_per_year must be in [8, 100000]");
    require(p.olr_b_wm2k > 0.0, "olr_b_wm2k must be positive");
    require(p.diffusion_wm2k >= 0.0, "diffusion_wm2k must not be negative");
    require(p.mixed_layer_depth_m > 0.0, "mixed_layer_depth_m must be positive");
    require(p.albedo_ocean >= 0.0 && p.albedo_ocean <= 1.0, "albedo_ocean must be in [0, 1]");
    require(p.albedo_ice >= 0.0 && p.albedo_ice <= 1.0, "albedo_ice must be in [0, 1]");
    require(p.ice_transition_k > 0.0, "ice_transition_k must be positive");
    require(p.lapse_rate_k_per_km >= 0.0, "lapse_rate_k_per_km must not be negative");
    require(p.max_spinup_years >= 1, "max_spinup_years must be at least 1");
    require(p.tolerance_k > 0.0, "tolerance_k must be positive");
}

ZonalClimate::ZonalClimate(const star::StarSystem& star, const ClimateParams& params)
    : params_(params), year_days_(star.year_days()) {
    require(params_.bands >= 4 && params_.bands <= 100'000, "bands must be in [4, 100000]");
    detail::check_climate_params(require, params_);
    heat_capacity_ = kWaterHeatCapacity * params_.mixed_layer_depth_m;
    build_bands();
    fill_insolation(star);
    spin_up(equilibrium());
    year_statistics();
}

void ZonalClimate::build_bands() {
    // Bands of equal latitude width: finer near the poles than equal areas.
    const int n = params_.bands;
    const double dphi = kPi / n;
    latitude_.resize(index(n));
    area_.resize(index(n));
    for (int j = 0; j < n; ++j) {
        const double lo = -0.5 * kPi + j * dphi;
        latitude_[index(j)] = lo + 0.5 * dphi;
        area_[index(j)] = 0.5 * (std::sin(lo + dphi) - std::sin(lo));
    }
    // Flux across the edge between bands j and j+1: D cos φ_e (T_{j+1} − T_j) / Δφ.
    coupling_.resize(index(n) - 1);
    for (int j = 0; j + 1 < n; ++j) {
        coupling_[index(j)] = params_.diffusion_wm2k * std::cos(-0.5 * kPi + (j + 1) * dphi) / dphi;
    }
}

void ZonalClimate::fill_insolation(const star::StarSystem& star) {
    const int steps = params_.steps_per_year;
    const double dt_days = year_days_ / steps;
    const std::size_t n = latitude_.size();
    insolation_.resize(index(steps) * n);
    for (int k = 0; k < steps; ++k) {
        const double t = (k + 0.5) * dt_days;
        const double flux = star.flux(t);
        const double declination = star.subsolar_latitude(t);
        for (std::size_t j = 0; j < n; ++j) {
            insolation_[index(k) * n + j] = flux * star::daily_mean_insolation_factor(latitude_[j], declination);
        }
    }
}

std::vector<double> ZonalClimate::equilibrium() const {
    const std::size_t n = latitude_.size();
    std::vector<double> mean_q(n, 0.0);
    for (int k = 0; k < params_.steps_per_year; ++k) {
        for (std::size_t j = 0; j < n; ++j) mean_q[j] += insolation_[index(k) * n + j] / params_.steps_per_year;
    }
    // Pseudo-time steps of a quarter of the radiative relaxation time.
    const double relax = 0.25 * heat_capacity_ / params_.olr_b_wm2k;
    std::vector<double> temp(n, params_.initial_temperature_c);
    for (int it = 0; it < 4000; ++it) {
        const std::vector<double> before = temp;
        step(temp, mean_q.data(), relax);
        double change = 0.0;
        for (std::size_t j = 0; j < n; ++j) change = std::max(change, std::abs(temp[j] - before[j]));
        if (change < 1e-9) break;
    }
    return temp;
}

void ZonalClimate::spin_up(std::vector<double> temp) {
    // A drift of d per year that decays over N years still leaves about d·N
    // to go, where N is the radiative relaxation time in years: the drift
    // must be below tolerance / N.
    const ClimateParams& p = params_;
    const std::size_t n = latitude_.size();
    const int steps = p.steps_per_year;
    const double dt = year_days_ / steps * kSecondsPerDay;
    const double relax_years = heat_capacity_ / p.olr_b_wm2k / (year_days_ * kSecondsPerDay);
    const double max_drift = p.tolerance_k / std::max(1.0, relax_years);
    samples_.assign(index(steps) * n, 0.0);
    for (int year = 1; year <= p.max_spinup_years; ++year) {
        for (int k = 0; k < steps; ++k) {
            std::copy(temp.begin(), temp.end(), samples_.begin() + static_cast<std::ptrdiff_t>(index(k) * n));
            step(temp, insolation_.data() + index(k) * n, dt);
        }
        double change = 0.0;
        for (std::size_t j = 0; j < n; ++j) change = std::max(change, std::abs(temp[j] - samples_[j]));
        spinup_years_ = year;
        if (change < max_drift) {
            converged_ = true;
            break;
        }
    }
}

void ZonalClimate::year_statistics() {
    const ClimateParams& p = params_;
    const std::size_t n = latitude_.size();
    const int steps = p.steps_per_year;
    annual_mean_.assign(n, 0.0);
    annual_min_.assign(n, 1e300);
    annual_max_.assign(n, -1e300);
    ice_season_.assign(n, 0.0);
    for (int k = 0; k < steps; ++k) {
        for (std::size_t j = 0; j < n; ++j) {
            const double t = samples_[index(k) * n + j];
            const double q = insolation_[index(k) * n + j];
            annual_mean_[j] += t / steps;
            annual_min_[j] = std::min(annual_min_[j], t);
            annual_max_[j] = std::max(annual_max_[j], t);
            ice_season_[j] += ice_cover(t) / steps;
            absorbed_ += area_[j] * q * (1.0 - albedo(t)) / steps;
            emitted_ += area_[j] * (p.olr_a_wm2 + p.olr_b_wm2k * t) / steps;
        }
    }
}

double ZonalClimate::band_latitude(int j) const { return latitude_[index(j)]; }

double ZonalClimate::ice_cover(double temperature_c) const {
    return 0.5 * (1.0 - std::tanh((temperature_c - params_.ice_temperature_c) / params_.ice_transition_k));
}

double ZonalClimate::albedo(double temperature_c) const {
    return params_.albedo_ocean + (params_.albedo_ice - params_.albedo_ocean) * ice_cover(temperature_c);
}

void ZonalClimate::step(std::vector<double>& t, const double* q, double dt) const {
    // (C/dt + B) T' − div(D grad T') = C/dt T + q (1 − α(T)) − A, solved with
    // the Thomas algorithm. Row j is divided by the band's width in x = sin φ
    // (2·area), which makes the transport conserve energy.
    const std::size_t n = t.size();
    const double c = heat_capacity_ / dt;
    thread_local std::vector<double> sub, diag, sup, rhs;
    sub.assign(n, 0.0);
    diag.assign(n, 0.0);
    sup.assign(n, 0.0);
    rhs.assign(n, 0.0);
    for (std::size_t j = 0; j < n; ++j) {
        const double width = 2.0 * area_[j];
        const double below = j > 0 ? coupling_[j - 1] / width : 0.0;
        const double above = j + 1 < n ? coupling_[j] / width : 0.0;
        sub[j] = -below;
        sup[j] = -above;
        diag[j] = c + params_.olr_b_wm2k + below + above;
        rhs[j] = c * t[j] + q[j] * (1.0 - albedo(t[j])) - params_.olr_a_wm2;
    }
    for (std::size_t j = 1; j < n; ++j) {
        const double m = sub[j] / diag[j - 1];
        diag[j] -= m * sup[j - 1];
        rhs[j] -= m * rhs[j - 1];
    }
    t[n - 1] = rhs[n - 1] / diag[n - 1];
    for (std::size_t j = n - 1; j-- > 0;) t[j] = (rhs[j] - sup[j] * t[j + 1]) / diag[j];
}

detail::Moment ZonalClimate::moment(double t_days) const {
    return detail::Moment::between_states(t_days, year_days_, params_.steps_per_year);
}

double ZonalClimate::band_value(int k, double latitude) const {
    const int n = params_.bands;
    const double u = std::clamp((latitude + 0.5 * kPi) / (kPi / n) - 0.5, 0.0, static_cast<double>(n - 1));
    const int j0 = std::min(static_cast<int>(u), n - 2);
    const double w = u - j0;
    return (1.0 - w) * sample(k, j0) + w * sample(k, j0 + 1);
}

double ZonalClimate::temperature(double t_days, double latitude) const {
    return moment(t_days)([&](int k) { return band_value(k, latitude); });
}

double ZonalClimate::surface_temperature(double t_days, double latitude, double height_km) const {
    return temperature(t_days, latitude) - params_.lapse_rate_k_per_km * std::max(0.0, height_km);
}

double ZonalClimate::global_mean_temperature(double t_days) const {
    const detail::Moment now = moment(t_days);
    double sum = 0.0;
    for (int j = 0; j < params_.bands; ++j) {
        sum += area_[index(j)] * now([&](int k) { return sample(k, j); });
    }
    return sum;
}

double ZonalClimate::global_annual_mean_temperature() const {
    double sum = 0.0;
    for (std::size_t j = 0; j < area_.size(); ++j) sum += area_[j] * annual_mean_[j];
    return sum;
}

double ZonalClimate::ice_area(double t_days) const {
    const detail::Moment now = moment(t_days);
    double sum = 0.0;
    for (int j = 0; j < params_.bands; ++j) {
        sum += area_[index(j)] * ice_cover(now([&](int k) { return sample(k, j); }));
    }
    return sum;
}

double ZonalClimate::permanent_ice_area() const {
    double sum = 0.0;
    for (std::size_t j = 0; j < area_.size(); ++j) sum += area_[j] * ice_cover(annual_max_[j]);
    return sum;
}

}  // namespace sphorex::climate
