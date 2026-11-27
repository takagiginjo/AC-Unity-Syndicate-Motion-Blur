# Probe for Assassin's Creed Unity and Syndicate

> **Status: Experimental / Learning purposes.** This repository contains research and diagnostic tools, not a production-ready motion blur mod.


A ReShade add-on that changes nothing in the game. It writes a log of what the
game does with TXAA and motion vectors, and saves the shaders that mention
motion, velocity, temporal, TXAA, TAA, reprojection, jitter or history next to
the add-on, in a `...-shaders` folder.

Copy `00-ACUnity-Probe.addon64` (or the Syndicate one) next to the game's exe,
with ReShade installed (the version with add-on support), turn TXAA on in the
game's options, play for two minutes in the open, and send the `.log` file. If
a `...-shaders` folder appears, send the files in it as well.
