# What's new in Third Planet 1.1

Third Planet 1.1 is built for MPC OS 3.11, which opened new doors to plugins. This page lists what the new
version adds, what each feature does, why it is there, and how to use it. It is written to be read aloud in
the video about the release.

Requires MPC OS 3.11 or later.

## Third Planet plays your other instruments (MIDI out per layer)

**What.** Each of Third Planet's four playing layers (the Drone, the Sequence, the Lead and Sequence 2) can now
send its notes out as MIDI, instead of its own sound or as well as it. Third Planet shows up on the MPC as a MIDI
input called **Third Planet Out**, with each layer on its own channel: Drone on channel 1, Seq on 2, Lead on 3,
Seq 2 on 4. Any track can listen to it, so one layer can play a Fabric pad, another a Bassline, another a drum
program, all in time with the piece and all following its chords.

**Why.** Third Planet writes music: chords that walk, sequences that evolve, a lead that answers. Until now you
could only hear it through its own FM voices. MPC OS 3.11 lets a plugin offer a MIDI port of its own, and that
turns Third Planet into a composer for the whole MPC: keep its harmony and its motion, and choose the sounds
from everything else on the machine.

**How.**

1. On Third Planet's PLAY page, set a layer's **out** to **MIDI** (only the notes go out) or **Both** (you hear it
   and the notes go out). Drone, Lead and Seq 2 also have the switch on their own pages.
2. On another track, open the track settings and set **Input Port** to **Third Planet Out**, **Input Channel**
   to the layer's channel (1 Drone, 2 Seq, 3 Lead, 4 Seq 2), and **Monitor** to **In**.
3. Press Play. That track now plays the layer with its own instrument, even when it is not the track you are
   on. On LAYERS, a small signal beside a layer's name shows that its notes are going out.

Keep Third Planet's own track listening to its pads (not to All Ports), so the notes it sends do not come back
to it.

## A tile and an icon of its own

**What.** In Sounds mode, Third Planet now has its own tile among the instruments: a deep blue night sky, a red
planet on its orbit, the chord's disc with its ring of dots, and the name in big cream letters. On the Main
screen, the TRACK EDIT button of a Third Planet track shows a round icon in the same look, with the white arrow
the MPC's own instruments have.

**Why.** Before, Third Planet was a plain grey tile with its name, and the Track Edit button showed the generic
plugin icon. Now it is found at a glance and looks like a finished instrument next to the MPC's own. The tile and
the icon use the motifs of the SKY page, so the tile, the icon and the screen read as one product.

**How.** Nothing to do: press SOUNDS, choose Plugins, and the tile is there. (After installing the update, restart
the MPC once so it loads the new pictures.)

## Take the chords with you (progression export)

**What.** A new button on the CHORDS page, Export chords, saves the piece's chord progression as an MPC
progression file. The chords of the eight slots go in their order, each with its name and the same voicing the
Drone plays for it, in the piece's key and scale. The file goes into MPC Documents, Progressions, Third Planet,
named after the piece, "TP Phaedra 1", "TP Phaedra 2" and so on, so a press never overwrites the one before. The
line under the button says "Saved TP Phaedra 1", or what went wrong.

**Why.** Third Planet's chord walk writes good progressions, but until now they lived only inside the plugin.
MPC OS 3.11 can read progression files that others write, and Pad Perform's Progressions mode puts a chord on
each pad. Now a progression you like becomes the MPC's own: play the same chords on the pads with any other
instrument, record a bass line or a pad part over them, or keep the chords of a piece for a later project.

**How.** Let the piece play until you like its chords (or write them yourself on the CHORDS page), then tap
Export chords. The MPC reads its progressions only when it starts, so to use the new one now, open the browser,
go to MPC Documents, Progressions, Third Planet and load the file. Then, on any track, open Pad Perform, choose
Progressions, and pick "TP Phaedra 1". After the next restart all your exported progressions are in the list by
themselves.

## A clearer screen

**What.** The touch screen is easier to read and to hit. On the PATTERN page the sixteen steps and accents are
bigger square pads, spread across the whole width, with bigger numbers under them. On the LAYERS page the Mute,
Solo, Nudge and Shake buttons are taller, and a muted or soloed layer lights its whole button. Small captions all
over the plugin are larger: the line at the top of every page, the names under the buttons, the steps' numbers, a
layer's OUT word. And on the LAYERS page, while the piece plays, a layer that sends its notes out over MIDI shows a
small signal next to its name: a dot with three waves going out to the right. On SKY, the strip along the bottom
(Filter to Mode, the sixteen values the Q-Links turn) has bigger names and values, and the night sky behind the stars
has a soft deep-blue glow.

**Why.** MPC OS 3.11 and the new plugin kit check every screen against the MPC's own rules: text you can read at
arm's length, buttons big enough for a finger. Third Planet's steps had become squashed in the update, and some
text was too small to read on the device; now it all meets those rules. The signal answers a question the new
MIDI out raises: which layers are playing other instruments right now? It shows only when something is really
going out, so it never just decorates. SKY is the page you play from, yet the names in its bottom strip were the
smallest text on it and the values little bigger, hard to read from where you stand at the MPC. And SKY is a star chart: a faint blue glow
makes it read as a night sky, while the orbits stay black and the text stays clear.

**How.** Nothing to set: the pages look this way after the update. To see the signal, set a layer's out to MIDI or
Both (PLAY page, or the layer's own page) and let the piece play: the signal shows beside that layer's name on
LAYERS, and goes away when you stop or set the out back to Sound.

## Choices you can see

**What.** A double tap on a value that is a choice, not a number (a piece, a root note, a mode, a voice, a time
division), now opens the big round value window with the choice's name in it: turn the DATA wheel or drag to step
through the choices. Until now it opened a list with a header and nothing in it.

**Why.** The empty list had been there since 1.0, in every plugin built with this kit. We measured it on the MPC:
the MPC's list window fills itself from the entries Akai's own instruments carry, and has nothing to list for a
plugin's parameter, even with the choices' names in the skin. The round window does show those names, so a choice now
opens the same window a number does.

**How.** Double-tap Piece, Root, Mode or Drift on SKY (or tap a voice or time on a layer's page), turn the wheel, and
tap outside the window to close it.

## Under the hood

- Built with the MPC Plugin SDK 1.2: on the MPC's screen, buttons are bigger and text is lighter.
