#include "AmqpTransport.h"

#include <amqp.h>
#include <amqp_tcp_socket.h>
#include <sys/time.h>

#include <cstring>
#include <utility>
#include <vector>

namespace sentinel::worker {
namespace {

constexpr amqp_channel_t kChannel = 1;

timeval to_timeval(std::chrono::milliseconds ms) {
  timeval tv{};
  tv.tv_sec = static_cast<time_t>(ms.count() / 1000);
  tv.tv_usec = static_cast<suseconds_t>((ms.count() % 1000) * 1000);
  return tv;
}

std::string describe(const amqp_rpc_reply_t& r) {
  switch (r.reply_type) {
    case AMQP_RESPONSE_NORMAL:
      return "ok";
    case AMQP_RESPONSE_LIBRARY_EXCEPTION:
      return std::string("library error: ") + amqp_error_string2(r.library_error);
    case AMQP_RESPONSE_SERVER_EXCEPTION:
      if (r.reply.id == AMQP_CONNECTION_CLOSE_METHOD) {
        const auto* m = static_cast<amqp_connection_close_t*>(r.reply.decoded);
        return "server closed connection: " + std::to_string(m->reply_code) + " " +
               std::string(static_cast<const char*>(m->reply_text.bytes), m->reply_text.len);
      }
      if (r.reply.id == AMQP_CHANNEL_CLOSE_METHOD) {
        const auto* m = static_cast<amqp_channel_close_t*>(r.reply.decoded);
        return "server closed channel: " + std::to_string(m->reply_code) + " " +
               std::string(static_cast<const char*>(m->reply_text.bytes), m->reply_text.len);
      }
      return "server exception, method id " + std::to_string(r.reply.id);
    default:
      return "unknown reply";
  }
}

void expect_ok(const amqp_rpc_reply_t& r, const char* what) {
  if (r.reply_type != AMQP_RESPONSE_NORMAL) {
    throw TransportError(std::string(what) + " failed: " + describe(r));
  }
}

void expect_status(int status, const char* what) {
  if (status != AMQP_STATUS_OK) {
    throw TransportError(std::string(what) + " failed: " + amqp_error_string2(status));
  }
}

amqp_bytes_t bytes_of(const std::string& s) { return amqp_cstring_bytes(s.c_str()); }

}  // namespace

class AmqpTransport::Impl {
 public:
  explicit Impl(AmqpConfig config) : config_(std::move(config)), conn_(amqp_new_connection()) {
    if (conn_ == nullptr) {
      throw TransportError("cannot allocate AMQP connection");
    }
    try {
      open();
    } catch (...) {
      shutdown();
      throw;
    }
  }

  ~Impl() { shutdown(); }
  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;
  Impl(Impl&&) = delete;
  Impl& operator=(Impl&&) = delete;

  std::optional<Delivery> next(std::chrono::milliseconds timeout) {
    if (!config_.consume) {
      throw TransportError("this connection is publish-only");
    }
    amqp_maybe_release_buffers(conn_);
    amqp_envelope_t envelope;
    const timeval tv = to_timeval(timeout);
    const amqp_rpc_reply_t r = amqp_consume_message(conn_, &envelope, &tv, 0);

    if (r.reply_type == AMQP_RESPONSE_NORMAL) {
      Delivery d;
      d.tag = envelope.delivery_tag;
      d.body.assign(static_cast<const char*>(envelope.message.body.bytes),
                    envelope.message.body.len);
      amqp_destroy_envelope(&envelope);
      return d;
    }
    if (r.reply_type == AMQP_RESPONSE_LIBRARY_EXCEPTION) {
      if (r.library_error == AMQP_STATUS_TIMEOUT) {
        return std::nullopt;
      }
      if (r.library_error == AMQP_STATUS_UNEXPECTED_STATE) {
        // A non-delivery frame arrived (heartbeat, or the broker closing the channel).
        amqp_frame_t frame;
        const timeval none{0, 0};
        if (amqp_simple_wait_frame_noblock(conn_, &frame, &none) == AMQP_STATUS_OK) {
          check_for_close(frame);
        }
        return std::nullopt;
      }
    }
    throw TransportError("consume failed: " + describe(r));
  }

  void ack(std::uint64_t tag) {
    expect_status(amqp_basic_ack(conn_, kChannel, tag, 0), "basic.ack");
  }

  // Returns false when the message was `mandatory` and the broker returned it (no queue bound).
  bool publish(const std::string& routing_key, const std::string& body, bool mandatory) {
    amqp_basic_properties_t props;
    std::memset(&props, 0, sizeof props);
    props._flags = AMQP_BASIC_CONTENT_TYPE_FLAG | AMQP_BASIC_DELIVERY_MODE_FLAG;
    props.content_type = amqp_cstring_bytes("application/json");
    props.delivery_mode = AMQP_DELIVERY_PERSISTENT;

    // rabbitmq-c takes a non-const pointer but only reads: hand it a private copy rather than
    // casting the caller's const string (one copy of the event per publish, small next to the
    // network send).
    std::string payload_copy = body;
    amqp_bytes_t payload;
    payload.len = payload_copy.size();
    payload.bytes = payload_copy.data();
    expect_status(amqp_basic_publish(conn_, kChannel, bytes_of(config_.exchange),
                                     bytes_of(routing_key), mandatory ? 1 : 0, 0, &props, payload),
                  "basic.publish");
    return wait_for_confirm();
  }

 private:
  void open() {
    std::string url = config_.url;  // amqp_parse_url edits its argument in place
    std::vector<char> mutable_url(url.begin(), url.end());
    mutable_url.push_back('\0');
    amqp_connection_info info{};
    amqp_default_connection_info(&info);
    if (amqp_parse_url(mutable_url.data(), &info) != AMQP_STATUS_OK) {
      throw TransportError("invalid AMQP url");
    }
    if (info.ssl != 0) {
      throw TransportError("amqps:// is not supported yet");
    }

    amqp_socket_t* socket = amqp_tcp_socket_new(conn_);
    if (socket == nullptr) {
      throw TransportError("cannot create socket");
    }
    const timeval tv = to_timeval(config_.connect_timeout);
    expect_status(amqp_socket_open_noblock(socket, info.host, info.port, &tv), "connect");

    const std::string vhost = effective_vhost(info.vhost);
    // amqp_login is a variadic C API (SASL arguments).
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg,hicpp-vararg)
    expect_ok(amqp_login(conn_, vhost.c_str(), 0, 131072, config_.heartbeat_seconds,
                         AMQP_SASL_METHOD_PLAIN, info.user, info.password),
              "login");
    amqp_channel_open(conn_, kChannel);
    expect_ok(amqp_get_rpc_reply(conn_), "channel.open");

    amqp_confirm_select(conn_, kChannel);  // publisher confirms
    expect_ok(amqp_get_rpc_reply(conn_), "confirm.select");

    if (!config_.consume) {
      return;  // publish-only connection: no queue, no consumer
    }

    amqp_queue_declare(conn_, kChannel, bytes_of(config_.queue), 0, /*durable=*/1, 0, 0,
                       amqp_empty_table);
    expect_ok(amqp_get_rpc_reply(conn_), "queue.declare");
    amqp_queue_bind(conn_, kChannel, bytes_of(config_.queue), bytes_of(config_.exchange),
                    bytes_of(config_.binding_key), amqp_empty_table);
    expect_ok(amqp_get_rpc_reply(conn_), "queue.bind");
    amqp_basic_qos(conn_, kChannel, 0, static_cast<std::uint16_t>(config_.prefetch), 0);
    expect_ok(amqp_get_rpc_reply(conn_), "basic.qos");
    amqp_basic_consume(conn_, kChannel, bytes_of(config_.queue), amqp_empty_bytes, 0, /*no_ack=*/0,
                       0, amqp_empty_table);
    expect_ok(amqp_get_rpc_reply(conn_), "basic.consume");
  }

  // With prefetch 1 the only unacknowledged delivery is the one being processed, so no new
  // deliveries can arrive while we wait for the confirm of the event we just published. Returns
  // false when the broker returned the (mandatory) message before confirming it: no queue took it.
  bool wait_for_confirm() {
    const timeval tv = to_timeval(config_.confirm_timeout);
    bool routed = true;
    for (;;) {
      amqp_frame_t frame;
      const int status = amqp_simple_wait_frame_noblock(conn_, &frame, &tv);
      if (status == AMQP_STATUS_TIMEOUT) {
        throw TransportError("publisher confirm timed out");
      }
      expect_status(status, "wait for publisher confirm");
      if (frame.frame_type != AMQP_FRAME_METHOD || frame.channel != kChannel) {
        continue;
      }
      // NOLINTBEGIN(cppcoreguidelines-pro-type-union-access): amqp_frame_t is a C tagged union; the
      // frame type was checked just above, so the `method` member is the active one.
      if (frame.payload.method.id == AMQP_BASIC_ACK_METHOD) {
        return routed;
      }
      if (frame.payload.method.id == AMQP_BASIC_RETURN_METHOD) {
        routed = false;
        discard_returned_message();  // its header and body frames follow; the ack comes after
        continue;
      }
      if (frame.payload.method.id == AMQP_BASIC_NACK_METHOD) {
        throw TransportError("broker rejected the event (nack)");
      }
      check_for_close(frame);
      // NOLINTEND(cppcoreguidelines-pro-type-union-access)
    }
  }

  // Reads (and frees) the content of a message the broker returned, so the next frame read is the
  // publisher confirm again.
  void discard_returned_message() {
    struct Message {
      amqp_message_t value{};
      Message() = default;
      Message(const Message&) = delete;
      Message& operator=(const Message&) = delete;
      Message(Message&&) = delete;
      Message& operator=(Message&&) = delete;
      ~Message() { amqp_destroy_message(&value); }
    };
    Message returned;
    expect_ok(amqp_read_message(conn_, kChannel, &returned.value, 0), "read returned message");
  }

  static void check_for_close(const amqp_frame_t& frame) {
    if (frame.frame_type != AMQP_FRAME_METHOD) {
      return;
    }
    // NOLINTBEGIN(cppcoreguidelines-pro-type-union-access): C tagged union, frame type checked
    // above
    if (frame.payload.method.id == AMQP_CHANNEL_CLOSE_METHOD ||
        frame.payload.method.id == AMQP_CONNECTION_CLOSE_METHOD) {
      throw TransportError("broker closed the channel or connection");
    }
    // NOLINTEND(cppcoreguidelines-pro-type-union-access)
  }

  void shutdown() noexcept {
    if (conn_ == nullptr) {
      return;
    }
    amqp_channel_close(conn_, kChannel, AMQP_REPLY_SUCCESS);
    amqp_connection_close(conn_, AMQP_REPLY_SUCCESS);
    amqp_destroy_connection(conn_);
    conn_ = nullptr;
  }

  AmqpConfig config_;
  amqp_connection_state_t conn_;
};

AmqpTransport::AmqpTransport(AmqpConfig config)
    : impl_(std::make_unique<Impl>(std::move(config))) {}

AmqpTransport::~AmqpTransport() = default;

std::optional<Delivery> AmqpTransport::next(std::chrono::milliseconds timeout) {
  return impl_->next(timeout);
}

void AmqpTransport::ack(std::uint64_t tag) { impl_->ack(tag); }

void AmqpTransport::publish(const std::string& routing_key, const std::string& body) {
  static_cast<void>(impl_->publish(routing_key, body, /*mandatory=*/false));
}

bool AmqpTransport::publish_if_routed(const std::string& routing_key, const std::string& body) {
  return impl_->publish(routing_key, body, /*mandatory=*/true);
}

std::string effective_vhost(const char* parsed_vhost) {
  if (parsed_vhost == nullptr || *parsed_vhost == '\0') {
    return "/";
  }
  return parsed_vhost;
}

std::unique_ptr<ITransport> connect_amqp(const AmqpConfig& config) {
  return std::make_unique<AmqpTransport>(config);
}

}  // namespace sentinel::worker
