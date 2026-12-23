package org.themoonpeople.chronicletwo.demo;

/** The hub's names as words: the lists of port/src/online_words.hpp, whose order both must keep. */
final class DemoWords {
    private static final int OWN = 255;
    private static final String[] OWN_NAMES = {"SIRTOBYGIRL"};
    private static final String[] DESCRIBING = {
            "BRAVE", "SLEEPY", "MIGHTY", "CURIOUS", "LUCKY", "GRUMPY", "SHINY", "CLEVER", "HUNGRY", "SPEEDY", "GENTLE", "RUSTY",
            "GOLDEN", "SNEAKY", "COSMIC", "MERRY", "DUSTY", "NOBLE", "WOBBLY", "FEARLESS", "TINY", "GRAND", "BOUNCY", "CRUNCHY",
            "MOONLIT", "STORMY", "JOLLY", "HUMBLE", "DIZZY", "ROYAL", "WILD", "PATIENT"
    };
    private static final String[] NAMED = {
            "WRENCH", "TINKER", "ANGLER", "GOLFER", "INVENTOR", "BAKER", "PILOT", "CAPTAIN", "GARDENER", "PUMPKIN", "TRUMPET",
            "LANTERN", "TEAPOT", "ENGINE", "COMET", "BUTTERFLY", "DUMPLING", "GEAR", "BARREL", "COMPASS", "ROCKET", "PEBBLE",
            "SPANNER", "ACORN", "WHISTLE", "KETTLE", "ANCHOR", "MARBLE", "PICKLE", "FEATHER", "BISCUIT", "SPROCKET"
    };

    private DemoWords() {
    }

    static boolean own(int first) {
        return first == OWN;
    }

    static String name(int first, int second) {
        if (own(first)) return second >= 1 && second <= OWN_NAMES.length ? OWN_NAMES[second - 1] : "SOMEONE";
        return first < DESCRIBING.length && second < NAMED.length ? DESCRIBING[first] + " " + NAMED[second] : "SOMEONE";
    }
}
