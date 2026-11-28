package com.fuckingbms.cast

import org.junit.Assert.*
import org.junit.Test

class NavigationSuggestionsTest {
    @Test fun keepsExactCoordinatesAndDistinguishesSameNamedPlaces() {
        val places = DestinationSuggestion.parse("""{"tips":[
          {"name":" Central Station ","district":" North ","address":"1 Main St","point":[116.4,39.9]},
          {"name":"Central Station","district":"South","address":[],"point":[116.6,39.8]},
          {"name":"Central Station","district":"Duplicate","point":[116.4,39.9]},
          {"name":"Other","district":" Old Town ","address":"Old Town","point":[116.5,39.7]}
        ]}""")
        assertEquals(listOf("Central Station", "Central Station", "Other"), places.map { it.destination.name })
        assertEquals(listOf("North 1 Main St", "South", "Old Town"), places.map { it.detail })
        assertEquals(NavPoint(39.9, 116.4), places[0].destination.point)
        assertEquals(NavPoint(39.8, 116.6), places[1].destination.point)
    }

    @Test fun ignoresInvalidResultsAndLimitsVisibleChoices() {
        val good = (1..8).joinToString(",") { """{"name":"Place $it","point":[116.4,39.9]}""" }
        val places = DestinationSuggestion.parse("""{"tips":[null,[],
          {"name":"No location"},{"name":"Broken location","point":["NaN",39.9]},
          {"name":"Far away","point":[-181,86]},{"name":"Blank latitude","point":[116.4]},
          {"name":[],"point":[116.4,39.9]}, $good
        ]}""")
        assertEquals((1..4).map { "Place $it" }, places.map { it.destination.name })
        assertNull(NavigationDestination.gcjPoint(Double.NaN, 0.0))
        assertNull(NavigationDestination.gcjPoint(12.0, Double.POSITIVE_INFINITY))
    }

    @Test fun separatesNoResultsFromAnInvalidResponse() {
        assertTrue(DestinationSuggestion.parse("""{"tips":[]}""").isEmpty())
        assertThrows(Exception::class.java) { DestinationSuggestion.parse("{}") }
        assertThrows(IllegalArgumentException::class.java) { DestinationSuggestion.parse(" ".repeat(16_001)) }
    }
}
