#pragma once
// A full broker connection: the queue worker consumes, acknowledges and publishes on one.
// Implemented by worker/AmqpTransport.

#include "interfaces/IMessageConsumer.h"
#include "interfaces/IMessagePublisher.h"

namespace sentinel::worker {

class ITransport : public IMessageConsumer, public IMessagePublisher {};

}  // namespace sentinel::worker
