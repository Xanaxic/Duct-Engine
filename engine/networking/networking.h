#pragma once

// Aggregate public header for duct_networking (layer 12).
//
// Provides wire-scoped runtime identity types, an independent wire codec
// (PacketReader / PacketWriter), and an in-memory loopback transport. This
// module depends ONLY on duct_core. Higher-level features such as replication,
// RPC, prediction, and real sockets are built on top of this foundation.

#include "engine/networking/loopback_transport.h"
#include "engine/networking/network_ids.h"
#include "engine/networking/packet_reader.h"
#include "engine/networking/packet_writer.h"
