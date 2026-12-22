#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Render original circuit-inspired percussion. The 909 metal voices use a six-bit PCM stage."""
from math import cos, exp, pi, sin
from pathlib import Path
import random
import sys

RATE = 11025
TAU = 2 * pi

# Tunings and envelopes of the original FM338 voices.
KITS = (
    (
        ("kick", 53, .72, .01), ("snare", 178, .28, .63),
        ("tom", 92, .36, .045), ("tom", 126, .33, .045), ("tom", 169, .28, .05),
        ("rim", 500, .078, .12), ("clap", 950, .23, .86), ("bell", 553, .39, .01),
        ("metal", 330, .89, .27), ("metal", 606, .45, .25), ("metal", 606, .085, .27),
        ("conga", 167, .26, .03), ("conga", 219, .22, .03), ("conga", 286, .19, .03),
        ("rim", 1210, .072, .035), ("shaker", 800, .13, .86),
    ),
    (
        ("kick", 53, .48, .17), ("snare", 188, .33, .76),
        ("tom", 94, .39, .14), ("tom", 137, .36, .14), ("tom", 199, .31, .14),
        ("rim", 720, .10, .26), ("clap", 1180, .27, .91),
        ("pcm", 813, .092, .84), ("pcm", 813, .49, .79),
        ("pcm", 422, .89, .92), ("pcm", 864, .74, .41),
    ),
)


class Ring:
    """A damped second-order resonator, driven by a shaped trigger pulse."""

    def __init__(self, frequency, decay):
        self.radius = exp(-1 / (RATE * decay))
        self.coeff = 2 * self.radius * cos(TAU * frequency / RATE)
        self.a = self.b = 0

    def step(self, excitation):
        result = excitation + self.coeff * self.a - self.radius ** 2 * self.b
        self.b, self.a = self.a, result
        return result


def encode(values, scale, bits=8):
    ceiling = (1 << (bits - 1)) - 1
    return [
        round(max(-ceiling, min(ceiling, value * ceiling / scale)) * 113 / ceiling)
        for value in values
    ]


def render(spec, kit, lane):
    kind, freq, duration, color = spec
    rng = random.Random(338 + kit * 100 + lane)
    phase = low = slow = metal_low = metal_floor = 0
    body_ring = Ring(freq, duration / 6.5)
    overtone = Ring(freq * (1.55 if kind != "rim" else 2.73), duration / 13.0)
    # Six common oscillators feed the 808 metallic voices. The 909's ROM-style
    # material instead starts with independent damped inharmonic metal modes.
    metal_modes = (204, 298, 367, 516, 551, 801)
    pcm_ratios = (1.31, 1.91, 2.67, 3.13, 3.67, 4.11, 4.77, 5.21, 5.67, 6.18, 7.29)
    partials = [(freq * ratio, rng.uniform(.15, .85)) for ratio in pcm_ratios if freq * ratio < RATE * .47]
    samples, secondary = [], []
    for index in range(round(duration * RATE)):
        t = index / RATE
        white = rng.uniform(-1, 1)
        low += (white - low) * (.33 if kit else .21)
        slow += (low - slow) * .07
        noise = low - slow
        excite = (1 if 2 <= index < 11 else -.32 if 11 <= index < 15 else 0)
        env = exp(-6.5 * t / duration)
        phase += TAU * freq * (1 + (4.8 if kind == "kick" else .42) * exp(-t / .009)) / RATE
        extra = 0
        if not kit and kind in ("kick", "tom", "conga", "rim", "snare"):
            body = body_ring.step(excite) * (.025 if kind == "kick" else .06)
            ring = overtone.step(excite) * .044
            if kind == "kick":
                # Brief higher ring over the long bridged-T bass body.
                value = body + ring * .24 + color * white * exp(-t / .005)
            elif kind == "snare":
                value = body * .64 + ring * .40
                extra = color * noise * env * 1.7
            else:
                value = body + ring * .55 + color * noise * env
        elif kind == "kick":
            value = (sin(phase) + .115 * sin(2 * phase)) * env
            extra = (.38 * (white - low) + .63 * sin(phase * 4)) * exp(-t / .006)
        elif kind == "snare":
            value = (.70 * sin(phase) + .34 * sin(1.51 * phase)) * exp(-t / .047)
            extra = color * (white * .30 + noise * 1.5) * env
        elif kind == "clap":
            bursts = sum(exp(-(t - j * .010) / .004) for j in range(4) if t >= j * .010)
            value = noise * (bursts + .55 * env)
        elif kind == "metal":
            metal = sum(1 if (mode * t) % 1 < .49 else -1 for mode in metal_modes) / 6
            metal_low += (metal - metal_low) * .78
            metal_floor += (metal_low - metal_floor) * .53
            value = ((metal - metal_floor) * .84 + (metal_low - metal_floor) * .29
                     + color * (white - low) * .19) * env
        elif kind == "pcm":
            strike = sum(
                sin(TAU * center * t) * gain * exp(-t * (5 + center * .004) / duration)
                for center, gain in partials
            )
            value = strike * .46 + (white - low) * color * exp(-10 * t / duration)
        elif kind == "bell":
            value = (sin(phase) + .72 * sin(phase * 1.51) + color * (white - low)) * env
        elif kind == "shaker":
            value = noise * env * (.68 + .32 * sin(TAU * 90 * t))
        else:
            value = (sin(phase) + .34 * sin(phase * 1.54) + noise * color) * env
        fade = min(1, (index + 1) / 5) * min(1, (duration - t) * 180)
        samples.append(value * fade)
        secondary.append(extra * fade)
    scale = max(abs(a) + abs(b) for a, b in zip(samples, secondary))
    # Today's ROM waveforms are synthesized from scratch, then quantized like
    # early digital percussion rather than using any original ROM recording.
    main = encode(samples, scale, 6 if kind == "pcm" else 8)
    extra = encode(secondary, scale)
    while extra and not extra[-1]:
        extra.pop()
    return main, extra


def main(path):
    lines = ["/* Generated by gen_fm338_drums.py. */"]
    tables = []

    def array(name, values):
        lines.append(f"static const int8_t {name}[] = {{")
        lines.extend("    " + ", ".join(map(str, values[i:i + 24])) + "," for i in range(0, len(values), 24))
        lines.append("};")

    for kit, specs in enumerate(KITS):
        entries = []
        for lane, spec in enumerate(specs):
            name = f"fm338_pcm_{kit}_{lane}"
            values, attack = render(spec, kit, lane)
            array(name, values)
            if attack:
                extra = f"{name}_extra"
                array(extra, attack)
                entries.append(f"        {{{name}, {extra}, sizeof {name}, sizeof {extra}}},")
            else:
                entries.append(f"        {{{name}, 0, sizeof {name}, 0}},")
        tables.append(entries)
    lines.append("static const fm338_sample_t fm338_samples[2][16] = {")
    for entries in tables:
        lines.append("    {")
        lines.extend(entries)
        lines.append("    },")
    lines.append("};")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(lines) + "\n")


if __name__ == "__main__":
    main(Path(sys.argv[1]))
