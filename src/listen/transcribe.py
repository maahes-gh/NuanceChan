# Turns the sound of a piano into a MIDI file with bars, two hands and a tidy pedal.
#
#   python -I -X utf8 transcribe.py <sound> <folder of the DuET model> <new .mid> <empty folder>
#
# Transkun hears the notes, DuET finds the beats and the hands. The notes keep the
# time and the strength that were heard. Only the tempo track, the lengths and the
# pedal follow the beats. Every line on stdout is a small JSON object for the window.
import bisect
import json
import math
import subprocess
import sys
import wave
from collections import defaultdict
from fractions import Fraction
from pathlib import Path

TICKS = 960  # per quarter note
LIFT = 20  # the pedal comes up this many ticks before it goes down again
LONGEST = 3600  # seconds. Neither every site nor every file tells its length beforehand
KEYS = ["Cb", "Gb", "Db", "Ab", "Eb", "Bb", "F", "C", "G", "D", "A", "E", "B", "F#", "C#"]


class Unfit(Exception):
    pass


def tell(**words):
    print(json.dumps(words), flush=True)


def decode(sound, target, rate):
    import imageio_ffmpeg
    import numpy as np

    done = subprocess.run(
        [imageio_ffmpeg.get_ffmpeg_exe(), "-nostdin", "-v", "error",
         "-protocol_whitelist", "file",  # a playlist in disguise must not reach the network
         "-i", str(sound), "-map", "0:a:0",
         "-vn", "-c:a", "pcm_s16le", "-ar", str(rate), "-t", str(LONGEST + 2), str(target)],
        stdin=subprocess.DEVNULL)
    if done.returncode or not target.is_file():
        raise Unfit("mute")
    with wave.open(str(target), "rb") as stream:
        if stream.getnframes() > (LONGEST + 1) * rate:
            raise Unfit("long")
        samples = np.frombuffer(stream.readframes(stream.getnframes()), dtype="<i2")
        return samples.reshape(-1, stream.getnchannels()).astype(np.float32) / 32768


def hear(sound, folder):
    """Writes what Transkun hears and returns the file, or None if there is no note."""
    import torch
    from duet.audio import load_audio_model
    from transkun.Data import writeMidi

    model = load_audio_model("cpu")
    samples = torch.from_numpy(decode(sound, folder / "sound.wav", model.fs))
    # The model works through the piece in overlapping windows, one call for each.
    step = math.ceil(model.segmentHopSizeInSecond * model.fs / model.hopSize) * model.hopSize
    padding = 2 * math.ceil((model.segmentSizeInSecond - model.segmentHopSizeInSecond) * model.fs)
    windows = math.ceil((len(samples) + padding) / step)
    window, count = model.transcribeFrames, 0

    def counted(*args, **named):
        nonlocal count
        result = window(*args, **named)
        count += 1
        tell(step="hear", part=min(1, count / windows))
        return result

    model.transcribeFrames = counted
    with torch.inference_mode():
        notes = model.transcribe(samples)
    if not any(note.pitch > 0 for note in notes):
        return None
    heard = folder / "heard.mid"
    writeMidi(notes).write(str(heard))
    return heard


def understand(heard, model_folder, folder):
    """Lets DuET write its score of the notes. Returns the folder with its files."""
    import mido
    from duet import DuET

    length = mido.MidiFile(str(heard)).length
    model = DuET.from_pretrained(str(model_folder), device="cpu", local_files_only=True)
    score = folder / "score"
    try:
        model.transcribe(heard, score, progress=lambda window: tell(
            step="understand", part=min(1, (window["start_seconds"] + 32) / max(length, 1))))
    except Exception:
        # Drawing the page comes last and is not needed here.
        if not all((score / name).is_file() for name in ("score.npz", "notes.json", "frames.csv")):
            raise
    return score


def beat_times(score, onsets, frames):
    """The moment of every quarter note, and the meter, as DuET's own engraving finds them."""
    import numpy as np
    from duet.readable.config import Config
    from duet.readable.grid import build_grid, fix_rewinds
    from duet.readable.meter import analyse

    settings, quiet = Config(), lambda text: None
    meter, places, _, _, bars = analyse(score, onsets, quiet)
    if bars is None:
        places = fix_rewinds(onsets, places, float(meter.bar_q), settings, quiet, None)
    edges = bars and (np.array([bar[0] for bar in bars]), np.array([bar[3] for bar in bars]))

    def grid(places):
        return build_grid(frames, onsets, places, meter.bar_q, settings, quiet, pulse=meter.pulse_q, bars=edges)

    times, shift = grid(places)
    # The downbeats that were heard can show that every bar line is half a bar off.
    vote = getattr(shift, "half_vote", None)
    if (bars is None and settings.half_bar_shift and vote and vote[0] >= settings.half_bar_min_downbeats
            and vote[2] >= settings.half_bar_share and vote[1] <= settings.half_bar_max_on_bar):
        times, _ = grid(places + float(meter.bar_q) / 2)
    return np.asarray(times, dtype=float), meter


class Beats:
    """Converts between seconds and quarter notes. Bar lines are added on both sides
    until everything that was played lies between the first and the last beat."""

    def __init__(self, times, bar, first, last):
        import numpy as np

        lengths = np.clip(np.diff(times), .1, 8)
        before, after = (float(np.median(part)) for part in (lengths[:8], lengths[-8:]))
        self.added = bar * max(0, math.ceil((times[0] - first) / (before * bar)))
        self.start = float(times[0]) - self.added * before
        behind = last - self.start - self.added * before - lengths.sum()
        more = bar * max(1, math.ceil(behind / (after * bar)) + 1)
        micros = np.rint(np.concatenate([[before] * self.added, lengths, [after] * more]) * 1e6)
        self.micros = micros.astype(int).tolist()
        self.times = self.start + np.concatenate([[0], np.cumsum(micros) / 1e6])
        self.numbers = np.arange(len(self.times))

    def at(self, second):
        import numpy as np

        return float(np.interp(second, self.times, self.numbers))


def tidy_pedal(changes, attacks):
    """Pedal changes as (quarter, down). It goes down with the attack that it catches
    and comes up on an eighth, just as DuET writes it in a score."""
    marks = []  # [quarter, "down" | "again" | "up"]
    for place, down in changes:
        if down:
            nearest = bisect.bisect_right(attacks, place + .05) - 1
            caught = nearest >= 0 and place - attacks[nearest] < 1
            # As a simple fraction, so that half a beat that was played a little long still counts as half.
            target = Fraction(attacks[nearest]).limit_denominator(48) if caught else round(place * 2) / 2
            if marks and marks[-1][1] == "up" and target - marks[-1][0] <= .5:
                marks[-1] = [target, "again"]
            elif not marks or marks[-1][1] == "up":
                marks.append([target, "down"])
        elif marks and marks[-1][1] != "up":
            marks.append([max(marks[-1][0], round(place * 2) / 2), "up"])
    pedal, last = [], 0
    for place, kind in marks:
        tick = max(last, round(place * TICKS))
        if kind == "again":
            pedal.append((max(last, tick - LIFT), 0))
        pedal.append((tick, 0 if kind == "up" else 127))
        last = tick
    return pedal


def write(heard, score_folder, target):
    """The notes as they were heard, on the beats that DuET found."""
    import mido
    import numpy as np
    import pandas
    from duet.midi import read_performance_midi

    played = read_performance_midi(heard)
    with np.load(score_folder / "score.npz", allow_pickle=False) as data:
        score = dict(data)
    order = [record["input_id"] for record in json.loads((score_folder / "notes.json").read_text("utf-8"))]
    onsets, stops, strengths = (played[name][order] for name in ("ref_onset", "ref_offset", "ref_vel"))
    times, meter = beat_times(score, onsets, pandas.read_csv(score_folder / "frames.csv"))
    changes = list(zip(played["pedal_time"].tolist(), played["pedal_value"].tolist()))
    moments = [*onsets, *stops, *(moment for moment, _ in changes)]
    bar = max(1, round(float(meter.bar_q)))
    beats = Beats(times, bar, min(moments), max(moments))

    # Each hand gets a track. A key that is struck again ends the note before.
    hands = [defaultdict(dict), defaultdict(dict)]
    for (pitch, _, length, staff), onset, stop, strength in zip(score["notes"], onsets, stops, strengths):
        start = beats.at(onset)
        stop = start + max(length, 1 / 16) if length > 0 else beats.at(stop)
        tick, end = round(start * TICKS), round(stop * TICKS)
        hand = hands[int(staff) if staff in (0, 1) else int(pitch < 60)][int(pitch)]
        other = hand.get(tick, (0, 0))
        hand[tick] = max(end, tick + 1, other[0]), max(int(strength), 1, other[1])
    tracks = []
    for hand in hands:
        events = []
        for pitch, notes in hand.items():
            ticks = sorted(notes)
            for tick, following in zip(ticks, [*ticks[1:], math.inf]):
                end, strength = notes[tick]
                events.append((tick, 2, mido.Message("note_on", note=pitch, velocity=min(strength, 127))))
                events.append((min(end, following), 0, mido.Message("note_off", note=pitch)))
        tracks.append(events)
    attacks = sorted({beats.at(onset) for onset in onsets})
    pedal = tidy_pedal([(beats.at(moment), down > 0) for moment, down in changes], attacks)
    end = max(event[0] for events in tracks for event in events)
    if pedal and pedal[-1][1]:
        pedal.append((max(end, pedal[-1][0] + 1), 0))
    tracks[0] += [(tick, 1, mido.Message("control_change", control=64, value=value)) for tick, value in pedal]

    head = [(0, 0, mido.MetaMessage("time_signature", numerator=meter.num, denominator=meter.den))]
    head += [(beat * TICKS, 2, mido.MetaMessage("set_tempo", tempo=micros))
             for beat, micros in enumerate(beats.micros) if not beat or micros != beats.micros[beat - 1]]
    key = None
    for place, fifths in zip(score["bar_starts"], score["keys"]):
        if fifths != key and -7 <= fifths <= 7:
            key = fifths
            head.append((max(0, round((place + beats.added) * TICKS)), 1,
                         mido.MetaMessage("key_signature", key=KEYS[int(fifths) + 7])))
    midi = mido.MidiFile(type=1, ticks_per_beat=TICKS)
    for name, events in zip(("", "Right hand", "Left hand"), (head, *tracks)):
        track = mido.MidiTrack([mido.MetaMessage("track_name", name=name)] if name else [])
        now = 0
        for tick, _, message in sorted(events, key=lambda event: event[:2]):
            track.append(message.copy(time=tick - now))
            now = tick
        midi.tracks.append(track)
    midi.save(str(target))


def main():
    import torch

    # The memory is the bottleneck: ten threads took longer than six.
    torch.set_num_threads(min(6, torch.get_num_threads()))
    sound, model, target, folder = map(Path, sys.argv[1:])
    tell(step="hear", part=0)
    try:
        heard = hear(sound, folder)
    except Unfit as reason:
        tell(problem=str(reason))
        return
    if heard is None:
        tell(problem="silent")
        return
    tell(step="understand", part=0)
    try:
        write(heard, understand(heard, model, folder), target)
        tell(done="score")
    except Exception as error:
        # What was heard is a performance already, only without bars and with the pedal as it was.
        print(repr(error), file=sys.stderr)
        heard.replace(target)
        tell(done="heard")


if __name__ == "__main__":
    main()
