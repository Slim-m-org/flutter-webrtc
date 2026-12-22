// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef FLUTTER_SHELL_PLATFORM_COMMON_CLIENT_WRAPPER_TEXTURE_REGISTRAR_IMPL_H_
#define FLUTTER_SHELL_PLATFORM_COMMON_CLIENT_WRAPPER_TEXTURE_REGISTRAR_IMPL_H_

#include <flutter_linux/flutter_linux.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>

#include "include/flutter/texture_registrar.h"

struct FlTextureProxy;

namespace flutter {

class ClosedTextures;

// Wrapper around a FlTextureRegistrar that implements the
// TextureRegistrar API.
class TextureRegistrarImpl : public TextureRegistrar {
 public:
  // Far longer than the raster thread takes to upload one picture, and short
  // enough that closing many large ones does not pile up memory.
  static constexpr unsigned kReleaseDelayMs = 2000;

  // |release_delay_ms| is how long an unregistered texture is kept.
  explicit TextureRegistrarImpl(FlTextureRegistrar* texture_registrar_ref,
                                unsigned release_delay_ms = kReleaseDelayMs);
  virtual ~TextureRegistrarImpl();

  // Prevent copying.
  TextureRegistrarImpl(TextureRegistrarImpl const&) = delete;
  TextureRegistrarImpl& operator=(TextureRegistrarImpl const&) = delete;

  // |flutter::TextureRegistrar|
  int64_t RegisterTexture(TextureVariant* texture) override;

  // |flutter::TextureRegistrar|
  bool MarkTextureFrameAvailable(int64_t texture_id) override;

  // |flutter::TextureRegistrar|
  //
  // The engine only posts the removal to its raster thread and says nothing
  // when that is done, and a paint already under way uses the texture without
  // a reference. So |callback| runs after a delay with no copy in it. The
  // texture object itself then waits for the raster thread's next copy, since
  // only there can the engine delete its GL texture.
  void UnregisterTexture(int64_t texture_id,
                         std::function<void()> callback) override;

 private:
  // Handle for interacting with the C API.
  FlTextureRegistrar* texture_registrar_ref_;
  const unsigned release_delay_ms_;
  const std::shared_ptr<ClosedTextures> closed_textures_;
  // Frames are marked from decoder threads while the platform thread registers.
  std::mutex textures_mutex_;
  std::map<int64_t, FlTextureProxy*> textures_;
};

}  // namespace flutter

#endif  // FLUTTER_SHELL_PLATFORM_COMMON_CLIENT_WRAPPER_TEXTURE_REGISTRAR_IMPL_H_
