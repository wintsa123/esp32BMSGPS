package com.fuckingbms.cast

import java.time.Instant

/** Retains only state transitions. Device identifiers and raw GATT messages stay out of reports. */
internal object DiagnosticBleTrace {
    private const val CAPACITY = 32
    private val states = ArrayDeque<Pair<Instant, DeviceBleState>>()

    @Synchronized fun record(state: DeviceBleState) {
        if (states.lastOrNull()?.second == state) return
        if (states.size == CAPACITY) states.removeFirst()
        states.addLast(Instant.now() to state)
    }

    @Synchronized fun snapshot(): List<Pair<Instant, DeviceBleState>> = states.toList()
}
