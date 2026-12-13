<!--
 * This file is part of vimix - video live mixer
 *
 * **Copyright** (C) 2019-2023 Bruno Herbelin <bruno.herbelin@gmail.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
-->

# TouchOSC companion for vimix

Layouts for [TouchOSC](https://hexler.net) to control vimix from a tablet or a phone,
over the network with [Open Sound Control](https://github.com/brunoherbelin/vimix/wiki/Open-Sound-Control-API).

Full guide with screenshots: **[TouchOSC companion](https://github.com/brunoherbelin/vimix/wiki/TouchOSC-companion)** (vimix wiki).

## Files

- [`vimix.mk1.touchosc`](vimix.mk1.touchosc): layout for **TouchOSC Mk1** (the free, older version of the app).
- [`vimix.tosc`](vimix.tosc): layout for the current TouchOSC app (incomplete)

## Quick setup (TouchOSC Mk1)

1. Install TouchOSC Mk1 on the device: see [hexler.net/touchosc-mk1](https://hexler.net/touchosc-mk1#get).
2. Download [`vimix.mk1.touchosc`](vimix.mk1.touchosc) on the device.
3. In TouchOSC, select *Layout* > *Add from File*, and choose the downloaded file.
4. In the OSC settings of TouchOSC, enter the IP address of the computer running vimix, and the ports:
   **7000** to send to vimix, **7001** to receive from vimix
   (default ports; they can be changed in the *Settings* panel of vimix).
5. After loading a session in vimix, tap the orange **sync** button (lower left) to update TouchOSC.

## What it controls

- **Mixing** page: the output, and the alpha of up to 9 sources.
- **Source** page: the source currently selected in vimix.
- **Triggers** page: 16 trigger pads sending `/vimix/!0/value` to `/vimix/!15/value`; assign actions to them in
  vimix with the *Input Mapping* window, in the *OSC Triggers* tab.
  Any OSC client can send the same triggers, e.g. `/vimix/!9/value f 0.3`, `/vimix/!9/on`, `/vimix/!9/off`.
