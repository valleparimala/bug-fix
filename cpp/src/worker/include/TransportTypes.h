#pragma once
// Values and errors of the message-broker boundary (see interfaces/IMessageConsumer.h,
// IMessagePublisher.h, ITransport.h).

#include <cstdint>
#include <stdexcept>
#include <string>

namespace sentinel::worker {

// Connection-level failure: the worker reconnects and the unacknowledged message is redelivered.
class TransportError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

struct Delivery {
  std::uint64_t tag{0};
  std::string body;
};

}  // namespace sentinel::worker
