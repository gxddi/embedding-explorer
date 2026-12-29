#ifndef EXPLORER_EMBEDDER_HPP
#define EXPLORER_EMBEDDER_HPP

#include <cstdint> // int64_t
#include <iostream>
#include <mutex>
#include <stdexcept> // runtime_error
#include <string>

#include <torch/torch.h>
#ifdef USE_XPU
#include <torch/xpu.h> // Intel GPUs
#endif

#include <model.hpp>     // load_modules
#include <tokenizer.hpp> // load_tokenizer

constexpr int64_t vector_size = 768;     // Length of an embedding
constexpr size_t max_text_bytes = 32768; // Longer texts are cut
constexpr int64_t max_tokens = 2048;     // Context len

/*
 * Pick Intel GPU if there is one, CPU otherwise
 */
inline torch::Device pick_device() {
#ifdef USE_XPU
  if (torch::xpu::is_available())
    return torch::kXPU;
  std::cerr << "No usable Intel XPU device; using CPU.\n";
#endif
  return torch::kCPU;
}

// EmbeddingGemma model, shared by all threads
class Embedder {
public:
  Tokenizer tokenizer;
  torch::nn::Sequential model{nullptr};
  std::mutex model_mutex; // One text at a time

  Embedder() {
    torch::Device device = pick_device();
    tokenizer = load_tokenizer(EXPLORER_MODEL_PATH, device);
    model = load_modules(EXPLORER_MODEL_PATH, device);
    if (!tokenizer || !model)
      throw std::runtime_error("Model failed to load");
    model->eval();
  }

  /*
   * Embed text into a vector of 768 floats
   */
  torch::Tensor embed(const std::string &text) {
    std::lock_guard<std::mutex> lock(model_mutex);
    torch::NoGradGuard no_grad;

    // Tokenize
    torch::Tensor tokens =
        tokenizer(text.substr(0, max_text_bytes)).reshape({-1});
    tokens = tokens.slice(0, 0, max_tokens);

    // Forward pass
    torch::Tensor vector = model->forward(tokens)
                               .to(torch::kCPU)
                               .to(torch::kFloat32)
                               .reshape({-1})
                               .contiguous();

    // Check for wrong size, NaN and inf
    if (vector.numel() != vector_size ||
        !torch::isfinite(vector).all().item<bool>())
      throw std::runtime_error("Invalid embedding");
    return vector;
  }
};

#endif
