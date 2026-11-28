// SPDX-License-Identifier: MIT
#include "gui/app/png_writer.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincodec.h>

namespace sim::gui {

namespace {

template <class T>
void release(T*& p) {
  if (p != nullptr) {
    p->Release();
    p = nullptr;
  }
}

std::wstring widen(const std::string& s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(static_cast<std::size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  return w;
}

}  // namespace

std::string write_png_bgra(const std::string& path_utf8, const std::vector<std::uint8_t>& bgra,
                           unsigned width, unsigned height) {
  if (bgra.size() != static_cast<std::size_t>(width) * height * 4u) return "pixel buffer size";
  const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  const bool co_owned = SUCCEEDED(co);  // S_FALSE (already initialised) also needs CoUninitialize
  IWICImagingFactory* factory = nullptr;
  IWICStream* stream = nullptr;
  IWICBitmapEncoder* encoder = nullptr;
  IWICBitmapFrameEncode* frame = nullptr;
  IPropertyBag2* props = nullptr;
  std::string err;
  HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
  if (FAILED(hr)) err = "WIC factory";
  if (err.empty() && FAILED(factory->CreateStream(&stream))) err = "WIC stream";
  if (err.empty() && FAILED(stream->InitializeFromFilename(widen(path_utf8).c_str(), GENERIC_WRITE))) err = "open file";
  if (err.empty() && FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder))) err = "PNG encoder";
  if (err.empty() && FAILED(encoder->Initialize(stream, WICBitmapEncoderNoCache))) err = "encoder init";
  if (err.empty() && FAILED(encoder->CreateNewFrame(&frame, &props))) err = "frame";
  if (err.empty() && FAILED(frame->Initialize(props))) err = "frame init";
  if (err.empty() && FAILED(frame->SetSize(width, height))) err = "frame size";
  WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
  if (err.empty() && FAILED(frame->SetPixelFormat(&fmt))) err = "pixel format";
  if (err.empty() && fmt != GUID_WICPixelFormat32bppBGRA) err = "pixel format not accepted";
  if (err.empty() && FAILED(frame->WritePixels(height, width * 4u, static_cast<UINT>(bgra.size()),
                                               const_cast<BYTE*>(bgra.data())))) {
    err = "write pixels";
  }
  if (err.empty() && FAILED(frame->Commit())) err = "frame commit";
  if (err.empty() && FAILED(encoder->Commit())) err = "encoder commit";
  release(props);
  release(frame);
  release(encoder);
  release(stream);
  release(factory);
  if (co_owned) CoUninitialize();
  return err;
}

}  // namespace sim::gui
