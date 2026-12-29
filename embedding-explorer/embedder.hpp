#ifndef EXPLORER_EMBEDDER_HPP
#define EXPLORER_EMBEDDER_HPP

#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>

#include <torch/torch.h>
#ifdef USE_XPU
#include <torch/xpu.h>
#endif

#include <model.hpp>
#include <tokenizer.hpp>

// Length of the vector EmbeddingGemma turns a text into
constexpr int64_t vector_size = 768;

// The most of a text that is embedded, longer ones are cut
constexpr size_t max_text_bytes = 32768;
constexpr int64_t max_tokens = 2048;

inline torch::Device pick_device() {
#ifdef USE_XPU
  if (torch::xpu::is_available())
    return torch::kXPU;
  std::cerr << "No usable Intel XPU device; using CPU.\n";
#endif
  return torch::kCPU;
}

// The loaded model. Requests and the sync thread share it, one text at a time.
class Embedder {
public:
  Embedder() {
    torch::Device device = pick_device();
    tokenizer = load_tokenizer(EXPLORER_MODEL_PATH, device);
    model = load_modules(EXPLORER_MODEL_PATH, device);
    if (!tokenizer || !model)
      throw std::runtime_error("Model failed to load");
    model->eval();
  }

  // Turn a text into its vector, [768] floats on the CPU
  torch::Tensor embed(const std::string &text) {
    std::lock_guard lock(mutex);
    torch::NoGradGuard no_grad;
    torch::Tensor tokens =
        tokenizer(text.substr(0, max_text_bytes)).reshape({-1});
    tokens = tokens.slice(0, 0, max_tokens);
    torch::Tensor vector = model->forward(tokens)
                               .to(torch::kCPU)
                               .to(torch::kFloat32)
                               .reshape({-1})
                               .contiguous();
    if (vector.numel() != vector_size ||
        !torch::isfinite(vector).all().item<bool>())
      throw std::runtime_error("Invalid embedding");
    return vector;
  }

private:
  Tokenizer tokenizer;
  torch::nn::Sequential model{nullptr};
  std::mutex mutex;
};

#endif
