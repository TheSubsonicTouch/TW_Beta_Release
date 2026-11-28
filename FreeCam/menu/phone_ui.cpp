#include "phone_ui.h"
#include <algorithm>

namespace tw {
void PhoneUI::open(const std::vector<std::string>& props) {
    static const std::string prefix = "object-physical-vehicle-";
    vehicles_.clear();
    for (const auto& name : props) {
        if (name.compare(0, prefix.size(), prefix) == 0 && name.size() > prefix.size() &&
            std::find(vehicles_.begin(), vehicles_.end(), name) == vehicles_.end())
            vehicles_.push_back(name);
    }
    vehicle_ = 0; selection_ = 0; visible_ = true;
    status_ = vehicles_.empty() ? "No vehicle models found" : "Select a vehicle, then press Enter";
}
void PhoneUI::close() { visible_ = false; }
void PhoneUI::move(int delta) {
    if (!visible_ || !delta) return;
    selection_ = 1 - selection_;
}
void PhoneUI::vehicleStep(int delta) {
    if (!visible_ || selection_ != 0 || vehicles_.empty() || !delta) return;
    if (delta > 0) vehicle_ = (vehicle_ + 1) % vehicles_.size();
    else vehicle_ = (vehicle_ + vehicles_.size() - 1) % vehicles_.size();
}
std::string PhoneUI::selectedVehicle() const {
    return vehicles_.empty() ? std::string() : vehicles_[vehicle_];
}
std::string PhoneUI::vehicleLabel() const {
    const std::string name = selectedVehicle();
    const std::string prefix = "object-physical-vehicle-";
    return name.empty() ? "None available" : name.substr(prefix.size());
}
}
