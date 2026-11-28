#pragma once
#include <string>
#include <vector>

namespace tw {
// Platform-independent model for the custom phone overlay. No engine calls here.
class PhoneUI {
public:
    void open(const std::vector<std::string>& propNames);
    void close();
    bool visible() const { return visible_; }
    int selection() const { return selection_; }
    void move(int delta);
    void vehicleStep(int delta);
    std::string selectedVehicle() const;
    std::string vehicleLabel() const;
    std::size_t vehicleCount() const { return vehicles_.size(); }
    const std::string& status() const { return status_; }
    void setStatus(const std::string& status) { status_ = status; }
private:
    bool visible_ = false;
    int selection_ = 0;
    std::size_t vehicle_ = 0;
    std::vector<std::string> vehicles_;
    std::string status_;
};
}
