# Physics

Part of the [Sphorex reference](../REFERENCE.md).

What an edit leaves with nothing to hold it up falls: a cell, a wall, a whole tree. It comes straight down or turns over, brings down what it hits if that is not too strong for it, breaks if it is of stone, and is cells of the ball again where it stops. What is too heavy for what holds it gives way too, and explosions dig craters, throw blocks around and push over what stands near. All of it is by what each material weighs and bears, in round figures of the real ones.

<p align="center"><img src="../images/felled.gif" alt="A birch in the taiga, its trunk cut through: it comes down on its stump, leans, turns over to the left and lies on the ground" width="70%"></p>
<p align="center"><sub>A birch and the spruce behind it, cut through together 44 m away, in cells of 32 cm: they come down on what is left of their trunks, and turn over.</sub></p>

`CellFall` does it ([`cell_fall.hpp`](../../include/sphorex/terrain/cell_fall.hpp)), over cells that it reads and writes through two functions, so it needs no viewer, nor the rest of the planet:

```cpp
terrain::CellFall fall(ball, read, write);   // what a cell holds, and how to set some

write(dug);                                  // an edit...
fall.edited(cells_dug);                      // ...may have let something loose
while (!fall.still()) {
    fall.search(4096);                       // look for it, so many cells at a time
    fall.step(1.0 / 60.0);                   // and have it fall, for so many seconds
}

fall.explode(place, 50.0);                   // 50 kg of TNT
```

`falling()` gives the pieces on their way, to draw them, and `settle()` has all of it fall and stop at once. Only what is beside an edit is looked at, or beside what fell: what the terrain makes floating, or too weak, stays as it is until an edit beside it.

- [What holds what](#what-holds-what)
- [Falling](#falling)
- [Turning over](#turning-over)
- [Blows](#blows)
- [Cracks](#cracks)
- [Weight](#weight)
- [Explosions](#explosions)
- [Materials](#materials)
- [Fine cells](#fine-cells)
- [In the viewer](#in-the-viewer)
- [Its sources](#its-sources)
- [What it leaves out](#what-it-leaves-out)

## What holds what

Whole cells always touch, so whether two beside each other are joined follows from what they hold, and nothing is kept for it: `material_bond()` tells ([`cell_bond.hpp`](../../include/sphorex/terrain/cell_bond.hpp)).

| | | |
|---|---|---|
| two firm ones, or two of leaves | `Bond::Holds` | each holds the other |
| leaves on something firm | `Bond::Hangs` | it holds them, they do not hold it: a tree cut down does not stay up in the crown of the next |
| air or water in one of them | `Bond::None` | apart |

From the cells beside an edit, those joined to them are followed, the lowest first. If they lead 64 cells down, to a sea's ice or to more than 8 192 cells, they are held; if they end before, all of them are loose. With a tree go:

- the leaves nearer to it than to anything firm that stands, up to 12 cells away;
- what touches it only by an edge or a corner, as some branches and leaves do, if nothing else holds it;
- the twigs among its leaves that touch no other wood, which hold none of them;
- the snow on its leaves, which holds none of them and is shaken off as they fall.

## Falling

A piece falls straight down, each cell in its own column, so that wherever it stops its cells are cells of the ball again. It speeds up as gravity has it, up to 40 m/s, and to 3 m/s in water, where wood floats and rock sinks. It goes through leaves, which are gone, and stops where one of its firm cells would go into another.

## Turning over

What stops with its weight past the edge of what it stands on turns over that edge, to where there is nothing under it: a slab held at one end, say. So does what is slender, if it is higher than 4 m: a tower, a pillar or a wall some twice as high as it is wide, or more, and any tree with its wood taller than wide. These go away from who watches and to where they lean, a wall over one of its faces, if nothing right beside them is in the way; without room to turn they stay upright, and so does what is squat, as a house.

It turns faster and faster until something firm of it meets something firm that does not give way. There it is made of the ball's cells anew (`turned_cells()`): those that the turned piece fills best without sticking out of those beside them, as many as it had, and with the fewest more that join what came apart. A trunk one cell wide may lie along twice as many.

## Blows

What a piece hits as it turns over may give way. The firm cells joined to the one it hits are followed down to where they widen into the ground (over 256 of them in a level), and of the levels between, the one that would break first is found: the one with the least strength times section modulus for how high over it the blow comes. That gives the moment that breaks it, and with how far the material bends, the energy it takes. If what the piece has going sideways is more, all over that level comes loose and turns over the same way, and both go on with the energy left, shared by what they weigh. If not, the piece stops against it.

- A tree brings down a wall or a pillar of stone, or a tree much thinner than itself, and what those hit in turn. Another as thick stands, and the tree that fell leans on it.
- What is lower than it is thick, as the ground is, never breaks.
- Once 12 pieces are falling, nothing more gives way.

What comes straight down, or flies down out of an explosion, does the same to a roof or a floor: if nothing it lands on has something firm for 24 cells under it, as a wall has, and it has more energy than it takes to shear what is under it from what is around, it knocks that out, and both fall on, to the next floor and perhaps through it. So a block of stone goes from floor to floor of stone a cell thick, unless it is small and falls from low, and a floor of wood stops it.

On a wall no thicker than some 2 m, what comes down crushes its top, a cell at a time while it has the energy, but never down to its foot: two metres of stone let fall from a metre lie on a wall of stone, and from nine take half of it. A tree or a tower that turns over onto a roof sinks it likewise and goes on turning; the top of such a wall in its way is sheared off cell by cell, or the tree would lean on it and never get to the roof. A house of wood holds it.

## Cracks

What stops hard may break itself. A piece turning over is bent between the edge it turned over and what it met, the more the faster each part of it was going; one that came straight down is bent where it sticks out past what it stops on, or over a gap. It is looked at in slices a cell thick, along it and across, and the cut between two of them that is bent most for what it holds is its weak point: a neck, a level of windows, a course of something weaker. If a quarter of the energy it stops with is more than that takes, the crack runs through there, along the sides of the cells, and the halves go on as two pieces with the speed left, each to stop, and perhaps to break, on its own.

None breaks shorter than it is thick, nor once 12 are falling. So stone, which bends little, comes down in blocks, and the trunk of a tree whole. No crack is left in what does not come apart, and halves that end up touching are joined again, as any cells that touch.

## Weight

What an edit leaves held must also bear itself.

- **What has nothing under it**, a roof, a floor or an arm, hands its weight from cell to cell to what stands nearest. A joint bent or sheared more than its material bears breaks; its share goes round by the others, and what is left with none falls. A cell thick (0.9 m), rock sticks out some 10 m before it does, wood far more, and soil 0.7 m; held at both ends, twice as far.
- **What stands on the ground** is pressed at each level by all that is over it, and bent if that is not over its middle. A level that does not bear it crumbles to nothing, and what was on it comes down.

<p align="center"><img src="../images/pillar.jpg" alt="Three pictures of a pillar of sandstone: whole; with a hole through its foot, standing; and cut at the neck, its head leaning on what is left" width="80%"></p>
<p align="center"><sub>The pillar whole; dug through at the foot, where the two legs left bear it; and cut at the neck, its head come down and leaning on the rest.</sub></p>

What falls leaves others to bear more, which are looked at in turn. What is joined to more than 8 192 cells is taken to hold. In cells under half as large as those of 0.9 m, what stands on wood is also pushed by the wind, as if its weight were aside by a tenth of how high it is over there: a neck of a trunk that would bear it standing dead straight breaks.

## Explosions

An explosion is so many kilograms of TNT at a place, up to 1 000.

<p align="center"><img src="../images/blast.gif" alt="An explosion at a pillar of sandstone in the desert: a ball of fire, blocks of sand thrown around, and the pillar leaning and falling away" width="70%"></p>
<p align="center"><sub>500 kg of TNT at a pillar of sandstone: the crater at its foot, the sand thrown around in blocks, and the pillar, pushed, turning over away from it.</sub></p>

1. **The crater.** From the place it goes straight out through each cell, and is spent by how strong what it goes through is: 50 kg open some 3 m of soil and half as much of rock, eight times the charge twice as far, and what is behind stone is spared.
2. **Roofs and floors**, up to 6 cells thick, are pushed by the air and, in a room, by the gas shut in there, which presses by the charge over how much room there is: all of it if nothing is open, and none once half is. If that is more than what they weigh and what it takes to shear them from what is around, a roof goes up in blocks and a floor down. In a house of stone 7 m wide 5 kg have the roof off and 1 kg does not; in one of wood it stays until its walls go.
3. **What stands around**, up to 40 m away, is pushed by the air. What it sees from there is followed down as with a [blow](#blows), and turns over, away, if the push on all that faces it is more than its weakest level takes. So 500 kg lay down a wall of stone 8 m off and 2 kg do not.
4. **What is left without its foot** falls as after any edit, but away from the explosion.
5. **The rubble.** Of the crater, what was nearest is gone, and up to 28 blocks of one to four cells of the rest are thrown. They fly turning, go through leaves, bring down what is thin enough or fall back off it, and are cells of the ball again on top of where they come down. So a crater leaves its rubble around it, though less than was dug.

`crater()` only tells which cells would go, `held_in()` what they hold, and `exploded()` does the rest, for who writes them otherwise.

## Materials

`deep_material_matters()` ([`deep_material.hpp`](../../include/sphorex/terrain/deep_material.hpp)) gives each material four figures, those of green wood, sound stone and moist earth:

| | Density (t/m³) | Strength, bent (MPa) | Strength, pressed (MPa) | Bends before it breaks |
|---|---|---|---|---|
| bark (wood) | 0.65 | 45 | 20 | far |
| slate | 2.8 | 50 | 150 | hardly |
| basalt | 2.9 | 18 | 180 | hardly |
| rock, granite | 2.7 | 12 | 120 | hardly |
| sandstone | 2.3 | 7 | 70 | hardly |
| ice | 0.92 | 1.7 | 5 | hardly |
| clay | 1.8 | 1 | 5 | hardly |
| snow | 0.35 | 0.1 | 0.3 | hardly |
| grass | 1.4 | 0.05 | 0.2 | a little |
| soil | 1.5 | 0.03 | 0.12 | a little |
| sand | 1.6 | 0.005 | 0.02 | a little |
| leaves | 0.005 | 0 | 0 | |

How far it bends is why wood takes so much more to break than stone: the energy is the moment that breaks it by that. Those of most stones pressed are estimates, ten times those bent. The materials of [one's own](../extending.md#materials-of-ones-own) are as rock, unless `CellFall` is given other `Matters`.

## Fine cells

The limits above are for cells of 0.9 m. With finer ones (`deep.depth`) a tree is of many more cells, over a million in those of 8 cm, and the limits grow to take in as much of it, up to 2 097 152 cells to look for what is loose, and 32 768 for what bears.

**What is loose and what bears**, in cells finer than 25 cm, is told by blocks of them, 30 to 60 cm wide: a block is firm if half of it is. What is loose so may still be joined by a few cells, too few to count: those are weighed for what they are, and if they do not bear it all they crumble, and it falls. So a trunk of 1.3 m left on a neck of 24 cm comes down, and on one of 70 cm stands. Only what is too small for the blocks is told cell by cell.

**What falls**, if it is of more than 20 000 such cells, goes as its blocks too, which know what they weigh, where the middle of that is and how much of them is firm. The larger the piece the larger they are, from some 30 cm to 1.3 m, about 16 000 of them at most. By those it comes down, leans, turns over, hits and breaks, so where it does is known to the size of its blocks; its cells are only carried along to be drawn, and are the ball's again when it lies. It is made ready on another thread and written over many steps, for no frame to be of all its cells.

## In the viewer

Any digging lets loose what it held, and `X` and `Shift` `X` set off 50 and 500 kg ([Keys](../deep-planet.md#keys)). `F` chooses how what falls is drawn, from cell to cell or smoothly. It is all worked out on another thread while the frames go on, as [the deep planet](../deep-planet.md#keys) tells.

To take its animations, `--record-fall s` has what comes loose fall for `s` seconds a frame, after `--record-dig n` or `--record-blast kg` in the first:

```bash
./build-viewer/viewer/sphorex_viewer --stand -23.249109290093678 142.499578476932 --deep-height 1.7 \
    --look 336 4 --no-clouds --record 44 blast --record-blast 500 --record-fall 0.1
```

In them, what turns over by itself goes to the left, across the view, rather than away from the eye. Those of this page are made by `docs/make_images.sh` (its part `physics`).

## Its sources

`CellFall` only has its parts take turns ([`cell_fall.cpp`](../../src/sphorex/terrain/cell_fall.cpp)). Each is in files of its own beside it:

| | |
|---|---|
| `cell_cells` | the cells, as all the others read and write them |
| `cell_loose` | what is loose |
| `cell_bear` | what bears its weight |
| `cell_rough`, `cell_body` | both, and what falls, by blocks in fine cells |
| `cell_pieces` | the pieces, how they fall and are cells again |
| `cell_tip`, `cell_turn` | how they turn over, and the cells they lie in |
| `cell_blow`, `cell_break` | what they hit, and how they break |
| `cell_blast`, `cell_fly` | the explosions, and what they throw |
| `cell_mechanics.hpp` | how sections bend and what they take to break, for all |

Each piece says what it is doing, `FallingPiece::motion`: it falls, leans, turns, flies or lies.

## What it leaves out

- Pieces that fall go through each other.
- Nothing rolls, slides or bounces but what an explosion throws, and sand does not run.
- Nothing bends or cracks without coming apart, and what has stood a blow is as strong as before.
- [Water](terrain.md#edits) runs by rules of its own, and pushes nothing.
