#include "sphorex/climate/yearly_field.hpp"
#include "detail.hpp"

namespace sphorex::climate {

template <class T>
detail::Moment YearlyField<T>::moment(double t_days) const {
    return kind_ == SampleKind::State ? detail::Moment::between_states(t_days, year_days_, samples_)
                                      : detail::Moment::between_intervals(t_days, year_days_, samples_);
}

template <class T>
T YearlyField<T>::at(double t_days, std::size_t i) const {
    return moment(t_days)([&](int k) { return sample(k, i); });
}

template <class T>
std::vector<T> YearlyField<T>::field(double t_days) const {
    if (values_.empty()) return {};  // no samples to be between
    const detail::Moment now = moment(t_days);
    std::vector<T> out(cells_);
    for (std::size_t i = 0; i < cells_; ++i) out[i] = now([&](int k) { return sample(k, i); });
    return out;
}

template class YearlyField<double>;
template class YearlyField<Vec3>;

}  // namespace sphorex::climate
