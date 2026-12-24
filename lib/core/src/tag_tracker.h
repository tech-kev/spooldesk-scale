#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

// Macht aus einzelnen (auch mal misslungenen) Leseversuchen saubere Ereignisse "aufgelegt" und "weg".
class TagTracker {
 public:
  enum class Event : uint8_t { None, Placed, Gone };

  Event seen(uint32_t ms, const uint8_t* uid, size_t len);
  Event missed(uint32_t ms);

  bool present() const { return present_; }
  const std::string& uid() const { return uid_; }
  uint32_t place() const { return place_; }

  static std::string format(const uint8_t* uid, size_t len);
  static bool usable(const uint8_t* uid, size_t len);

 private:
  static constexpr uint32_t kGoneMs = 900;
  static constexpr int kGoneMisses = 3;

  bool present_ = false;
  std::string uid_;
  std::string other_;  // abweichende UID, die sich erst bestätigen muss
  uint32_t place_ = 0;
  uint32_t lastSeen_ = 0;
  int misses_ = 0;
};
