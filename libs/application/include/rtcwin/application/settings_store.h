#pragma once

#include "rtcwin/domain/types.h"

#include <QString>

namespace rtcwin::application {

class SettingsStore {
 public:
  explicit SettingsStore(QString file_path = {});
  ~SettingsStore() = default;

  SettingsStore(const SettingsStore&) = delete;
  SettingsStore& operator=(const SettingsStore&) = delete;

  domain::PrejoinOptions Load(QString* error = nullptr) const;
  bool Save(const domain::PrejoinOptions& options,
            QString* error = nullptr) const;

 private:
  QString file_path_;
};

}  // namespace rtcwin::application
