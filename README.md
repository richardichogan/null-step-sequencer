# Step Sequencer

A step sequencer for Ableton Live (AU and VST3). It follows Live's own clock and sends notes to any instrument.

The pattern goes round a ring. Taller blades are louder notes, and the arc at the foot of each one is how long it lasts.

- 1 to 32 steps, at 1/4, 1/8, 1/16 or 1/32 notes
- Note, velocity, length and chance for every step, and ties between them
- Swing that leans every second step
- Seven scales in any key, and an octave shift
- Up to eight patterns, played one after another, each with its own number of repeats
- Randomise, mutate, reverse, invert and Euclidean rhythms

## Use it

1. Put it on a MIDI track. On a second MIDI track with an instrument, set **MIDI From** to the first track and choose Step Sequencer in the box below. Set **Monitor** to **In**.
2. Click a step to add a note. Click a note to choose it, and click it again to take it away. Hold Shift to choose several.
3. Drag a note away from the middle to make it louder. The sliders on the right change the steps you have chosen, or every note if you have chosen none.
4. Press play in Live.

On the left, click a pattern's light to switch it on or off, and its number of repeats to change it.

## Build it

```bash
git clone --recurse-submodules https://github.com/richardichogan/null-step-sequencer.git
cd null-step-sequencer
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

To check the timing, build and run the tests:

```bash
cmake --build build --target SequencerTest && ./build/SequencerTest
```

## Status

Beta. The window uses the Hanken Grotesk typeface, under the SIL Open Font License (`Source/look/fonts/LICENSE`).
