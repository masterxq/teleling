# SPDX-License-Identifier: AGPL-3.0-or-later
# Connection policy (SyncScheduler). Depends on Qt Core and the core interface only, tested with fakes.
add_library(teleling_sync STATIC
    Backoff.cpp Backoff.h
    SyncClock.cpp SyncClock.h
    SyncPorts.h
    SyncScheduler.cpp SyncScheduler.h
)
target_link_libraries(teleling_sync PUBLIC teleling_common teleling_backend Qt6::Core)
