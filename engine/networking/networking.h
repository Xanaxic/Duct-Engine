#pragma once

// Aggregate public header for duct_networking (layer 12).
//
// Batch N0+N1 foundation slice: wire-scoped runtime identity, an independent
// wire codec, and an in-memory loopback transport. This module depends ONLY on
// duct_core. Replication, RPC, prediction, real sockets, and related features
// are deliberately deferred — see
// docs/plans/batch-N0-network-foundation-contract-spec.md §7.

#include "engine/networking/loopback_transport.h"
#include "engine/networking/network_ids.h"
#include "engine/networking/packet_reader.h"
#include "engine/networking/packet_writer.h"
