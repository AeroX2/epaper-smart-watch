#pragma once
struct SimHci {
  // Added to the real library by tools/patch_libraries.py.
  bool aclBufferFree() const;
};
extern SimHci HCI;
