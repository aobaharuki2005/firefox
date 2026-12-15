/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "AppleEncoderModule.h"

#include "AppleUtils.h"
#include "AppleVTEncoder.h"
#include "VideoUtils.h"

using mozilla::media::EncodeSupport;
using mozilla::media::EncodeSupportSet;
#include "AppleCMLinker.h"
#include "AppleCVLinker.h"
#include "AppleVTLinker.h"

namespace mozilla {

extern LazyLogModule sPEMLog;
#define LOGE(fmt, ...)                           \
  MOZ_LOG_FMT(sPEMLog, mozilla::LogLevel::Error, \
              "[AppleEncoderModule] {}: " fmt, __func__, ##__VA_ARGS__)
#define LOGD(fmt, ...)                           \
  MOZ_LOG_FMT(sPEMLog, mozilla::LogLevel::Debug, \
              "[AppleEncoderModule] {}: " fmt, __func__, ##__VA_ARGS__)

EncodeSupportSet AppleEncoderModule::SupportsCodec(CodecType aCodec) const {
  if (aCodec != CodecType::H264) {
    return EncodeSupportSet{};
  }
  return EncodeSupportSet{EncodeSupport::HardwareEncode,
                          EncodeSupport::SoftwareEncode};
}

EncodeSupportSet AppleEncoderModule::Supports(
    const EncoderConfig& aConfig) const {
  if (!CanLikelyEncode(aConfig)) {
    return EncodeSupportSet{};
  }
  // Only two temporal layers supported, and only from 11.3 and
  // more recent
  if (aConfig.mScalabilityMode == ScalabilityMode::L1T3 ||
      (aConfig.mScalabilityMode != ScalabilityMode::None && !OSSupportsSVC())) {
    return EncodeSupportSet{};
  }
  return SupportsCodec(aConfig.mCodec);
}

already_AddRefed<MediaDataEncoder> AppleEncoderModule::CreateVideoEncoder(
    const EncoderConfig& aConfig, const RefPtr<TaskQueue>& aTaskQueue) const {
  // The encoder calls CoreMedia/CoreVideo through the linker pointers, which
  // are only set by AppleDecoderModule::Init() in processes that decode.
  static const bool sLinked = AppleVTLinker::Link() && AppleCMLinker::Link() &&
                              AppleCVLinker::Link();
  if (!sLinked) {
    NS_WARNING("Failed to link Apple media frameworks for encoder");
    return nullptr;
  }
  RefPtr<MediaDataEncoder> encoder(new AppleVTEncoder(aConfig, aTaskQueue));
  return encoder.forget();
}

#undef LOGE
#undef LOGD

}  // namespace mozilla
