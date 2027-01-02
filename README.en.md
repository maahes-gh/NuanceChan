# NuanceChan

[日本語](README.md) | English

![NuanceChan banner. A character with a baton stands next to the app window, which shows the tempo and the velocity of a performance measure by measure](assets/banner.en.webp)

NuanceChan is a Windows app that makes a score in [MuseScore Studio](https://musescore.org/) or [MuseChan](https://github.com/MqcCheeze/MuseChan) play back the way you played it on the piano. It matches the MIDI recording of a performance with the notes of the score, then writes how hard each note was struck (velocity), the tempo and the pedal into a copy of the score. Without a MIDI file, you can start from a recording or a video.

Your score and MIDI file are never changed. The copy keeps its dynamics, hairpins, fermatas and other marks, so it looks the same in print.

**[Download for Windows 11 x64](https://github.com/maahes-gh/NuanceChan/releases/latest)**

The app speaks English and Japanese. The [Japanese README](README.md) is the main one.

## Installation

Open "Assets" in the latest of the [Releases](https://github.com/maahes-gh/NuanceChan/releases), then download and open the file whose name ends in `-Setup.exe`. You do not need administrator rights.

The installer is not signed. If Windows shows a warning, check where the file came from and what it is called. Do not run it if its SHA-256, a value that identifies the contents of a file, differs from the one on the release page.

## Writing a performance into a score

You need a score and a MIDI file of the same piece.

| File | What you can use |
|---|---|
| Score | Files in the format of MuseScore Studio 4.5 or later (`.mscz`, `.mscx`), and MuseChan scores in the same format (`.msczchan`) |
| Performance | MIDI files (`.mid`, `.midi`), recorded with a MIDI keyboard or transcribed from audio. Without one, use [a recording or a video](#transcribing-a-recording-or-a-video) |

Save older scores again with MuseScore Studio 4.5 or later, or with MuseChan, before you use them here.

1. Drop the score and the MIDI file on the window, or click the two boxes at the top to choose them. Matching starts as soon as both are there.
2. Tick what you want to transfer next to "Apply". Start with "Wider dynamics" off and "Tempo changes" on "Standard".
3. Check the graphs and the result at the bottom, then press "Save a copy".
4. Press "Open the saved score" or "Open in MuseChan" and play it.

<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="assets/write.en.webp">
  <img src="assets/write.en.gif" alt="A score and a MIDI file are dropped on the window, and the tempo and velocity lines rise from the left, measure by measure. After a click on &quot;Save a copy&quot;, the name of the saved score appears at the bottom left">
</picture>

If `Song.msczchan` and `Song.mid` are in the same folder, choosing one loads both. When several scores have the name of the MIDI file, `.msczchan` comes first, then `.mscz`, then `.mscx`. Press "Clear files" to empty both boxes before the next piece.

The copy is saved in the folder of the original and in the same format. `Song.msczchan` becomes `Song (performance).msczchan`, and saving again adds `Song (performance 2).msczchan`.

## Transcribing a recording or a video

NuanceChan can make the MIDI file from a recording or a video of a piano performance. It takes files on your PC and links of videos.

<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="assets/video.en.webp">
  <img src="assets/listen.en.gif" alt="A recording is dropped on the Performance box. The transcription starts and shows its progress. At the end the MIDI is matched with the score, and the chart appears">
</picture>

1. Drop the file on the window, or click the "Performance" box to choose it. For a link, press "Video link…" and paste the link of a video or a post.
2. Press "Transcribe". You can choose the score while you wait.
3. When the MIDI file is ready, it is loaded and matched with the score. If the window is minimized or you are using another app, a Windows notification tells you. Click it to return to NuanceChan.

| Source | What you can use |
|---|---|
| Audio file | `.mp3`, `.wav`, `.m4a`, `.aac`, `.flac`, `.ogg`, `.opus`, `.wma`, `.aiff` and others |
| Video file | `.mp4`, `.mov`, `.mkv`, `.webm`, `.avi`, `.wmv` and others |
| Video link | YouTube, Niconico, X, Instagram and the other [sites that yt-dlp supports](https://github.com/yt-dlp/yt-dlp/blob/master/supportedsites.md) |

You can also drop a link on the window or paste it there with Ctrl+V.

The first time, the app sets up its transcription tools. This downloads about 0.8 GB and takes about 1.6 GB on your disk. Transcription runs on the CPU of your PC and takes about as long as the music. The picture above shortens the wait.

The MIDI file is saved next to the score and under the same name. Matched with `Song.mscz`, it becomes `Song.mid`, so choosing the score is enough to load both later. A MIDI file that already has this name is not overwritten. The new one gets a number, as in `Song (2).mid`.

If no score is chosen, or if fewer than half of the notes match, the MIDI file goes to the "NuanceChan" folder in your Documents. When you then choose the right score and the notes match, the file moves next to it.

If you choose a file or a link that you transcribed before, you can use the saved MIDI file or transcribe it again. Your audio and video files are never changed. Audio downloaded from a link is deleted after the transcription.

> [!IMPORTANT]
> Use videos that you are allowed to download. It is up to you to check the terms of the site and the copyright.
> The DuET model used for the transcription is distributed under [CC BY-NC 4.0](https://creativecommons.org/licenses/by-nc/4.0/) and may not be used for commercial purposes.

[yt-dlp](https://github.com/yt-dlp/yt-dlp) downloads videos, [Transkun](https://github.com/Yujia-Yan/Transkun) hears the notes, and [DuET](https://github.com/wei-zeng98/DuET) finds the beats. The times and velocities of the notes stay as Transkun heard them. The pedal is adjusted to the beats that DuET found.

Other instruments and voices add wrong notes. Recordings and videos can be up to an hour long. Live streams and videos that need a login or a purchase cannot be used. Instagram and X may ask for a login even for public posts.

If a post holds several videos, the first one that can be downloaded is transcribed. Playlists and channel pages of YouTube and Niconico are not supported.

When a site changes and a download fails, NuanceChan updates yt-dlp and tries once more. You can also update it yourself with "Update yt-dlp" under ⓘ at the top right. "Remove tools…" in the same window deletes the transcription tools when you no longer need them.

## If you want more contrast

If the playback sounds flat, turn up "Wider dynamics". Soft passages become softer and loud ones louder.

<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="assets/width.en.webp">
  <img src="assets/width.en.gif" alt="Switching &quot;Wider dynamics&quot; to &quot;Slight&quot;, &quot;Medium&quot; and &quot;Strong&quot; raises the peaks of the velocity line and deepens its valleys. The title of the graph shows the range before and after">
</picture>

| Wider dynamics | The piece in the picture |
|---|---|
| Off | Velocity 36–96 |
| Slight | 28–104 |
| Medium | 25–108 |
| Strong | 22–113 |

How far it goes depends on the softest and the loudest notes you played in the piece. The outermost 1% on each side is left out, so that a single stray note does not decide. Velocity ends at 127, so the wider your own range already is, the less is added.

Even when you mean to play evenly, the velocity varies a little from note to note. A difference of up to 8 from the notes nearby in time and pitch counts as such a slip, and the app keeps it from standing out. 8 is half a step between two dynamic marks in MuseScore, such as mp and mf.

## If the tempo sounds uneven

If the playback speeds up and slows down abruptly in runs of short notes, switch to "Smooth". The vertical bars in the graph show how much the tempo changes within a measure, so you can compare the settings.

| Tempo changes | When to use it |
|---|---|
| Smooth | To even out single notes and keep only the changes that span several beats |
| Standard | To even out small slips in timing |
| Fine | To keep the changes between short notes, or to thin out the tempo marks yourself later |

<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="assets/window.en.webp">
  <img src="assets/tempo.en.gif" alt="Switching the tempo changes from &quot;Fine&quot; to &quot;Standard&quot; and &quot;Smooth&quot; makes the vertical bars shorter and the tempo marks fewer. Pointing at a measure shows its values">
</picture>

- The **tempo** line is the average of each measure. The ends of the vertical bars are the slowest and the fastest tempo in it, in BPM (quarter notes per minute).
- The **velocity** line is the average, and the band reaches from the softest to the loudest note.
- The blocks at the bottom show the **share of matched notes**. A measure with four notes or more turns orange when fewer than 60% of them match, and its number appears at the bottom of the window.

Point at the graph to see the values of a measure. With the keyboard, press Tab to reach the graph and use the left and right arrow keys. Home and End jump to the first and the last measure, and Esc closes the values.

"Playback is off by" compares the times that follow from the written tempo with the times at which the notes sounded in the performance. It gives the median and the largest difference over the matched positions, in milliseconds (ms). If you play one note early while the tempo stays steady, for example, that note sounds later in the playback than in your performance.

## Opening the copy in MuseChan

![A MuseChan score after saving. "Save another", "Show in folder" and "Open in MuseChan" are at the bottom right](assets/musechan.en.webp)

After you save a `.msczchan` file, the button at the bottom right becomes "Open in MuseChan". It opens the copy in MuseChan.

NuanceChan finds MuseChan by itself, even when it is installed in the place of MuseScore Studio and under the same name. It looks at the apps that open `.msczchan` and `.mscz` files, then at the folders where MuseScore is installed. If it finds nothing, "Choose MuseChan…" appears at the top. Press it and choose the program file (`.exe`) of MuseChan.

If you edit and save the original score, NuanceChan reads it again when you return to its window.

## What changes in the copy?

Only what you ticked next to "Apply" is changed. The original marks are silenced but stay in the score, so the dynamics and the tempo of the performance take over.

| Item | Silenced | Written |
|---|---|---|
| Velocity | Dynamics and hairpins | The velocity of each note, widened if you turned on "Wider dynamics". For notes without a match, it is estimated from the performance around them |
| Tempo | Tempo marks, rit. and fermatas. Pauses such as breaths are set to 0 seconds | Tempo marks that do not print |
| Pedal | The pedal marks of the score | Pedal marks that do not print |

**Where several voices have the same note at the same time**, only the longest one sounds and the others are silenced. If all of them sounded, one key would be louder than you played it. The silenced notes stay in the score and look the same. If they are equally long, the one on the upper staff or in the voice with the lower number sounds.

If you load a copy again, the tempo and pedal marks that NuanceChan added before are replaced, but only for the items you write this time.

**In pieces with repeats**, the app follows repeat signs, first and second endings, D.C., D.S. and Coda in the order of playing. For the velocity and the tempo you can choose "Average" or "First time". The pedal comes from the first time.

The average tempo is the average of the time that a beat takes. With 120 BPM the first time and 80 BPM the second time, a beat takes 0.625 seconds on average, which gives 96 BPM. The playback difference is measured against the averaged times too.

**In pieces with two or more parts**, not counting percussion, you can choose the instrument to match under "Part". Percussion is not matched. Tempo changes apply to the whole piece.

## Troubleshooting

### Few notes are matched

Check that the score and the performance agree in key, arrangement and number of repeats. Wrong notes, missing notes, long pauses and an introduction that is not in the score do not stop the matching. Transposed performances are not supported.

### The pedal cannot be written

If the MIDI file has no pedal data, "Keep the score's" is selected. Choose "Silence the score's" if you do not want to hear the pedal of the score either.

### The playback is further off than expected

A message appears at the bottom of the window if the score is set to swing. Turn swing off in MuseScore Studio or MuseChan and write the performance again.

Notes at the same position in the score sound together, even if you played the chord spread out. NuanceChan does not add or remove notes or correct their pitch.

## Language

At first the app follows the display language of Windows: Japanese on a Japanese system, English on all others. To change it, open ⓘ at the top right and choose under "Language". Copies saved from the Japanese window have "(演奏)" in their names instead of "(performance)".

## Updates and privacy

Except on its first start, the app checks GitHub for a new version once each time it starts. If you clear "Check for updates at startup" under ⓘ, it checks only when you press "Check for updates". Transcribing, matching and saving happen on your PC. Scores, MIDI files, recordings, videos, file names and settings are never sent.

To set up the transcription tools, the app connects to GitHub, PyPI and Hugging Face, where they are published. When you use the link of a video, it also connects to the site of the video.

When "Update available" appears, press "Open the download page" and download the new installer. Close NuanceChan and install the new version over the old one. Nothing is installed automatically.

To uninstall, use Windows Settings. This also removes the transcription tools. The transcribed MIDI files and the saved scores stay.

## Building from source

You need Visual Studio 2022 with the C++ desktop workload, CMake 3.22 or later, Qt 6.8 for MSVC 2022 x64, and PowerShell 7. Run this in the root of the project with the location of your Qt:

```powershell
./build.ps1 -QtDir ./out/Qt/6.8.3/msvc2022_64 -Package
```

`-QtDir` is the `msvc2022_64` folder that contains `bin` and `lib`. When the build and the tests succeed, the app is `out/app/NuanceChan.exe`.

`-Package` and `-Installer` create `out/app` from scratch. If the paths get too long, choose a separate folder near the root of the drive with `-OutDir`.

To make the installer, install [Inno Setup 6](https://jrsoftware.org/isdl.php) and use `-Installer` instead of `-Package`. The installer and a file with its SHA-256 appear in the output folder.

## License

NuanceChan is licensed under the [GNU General Public License v3.0](LICENSE). The licenses of the bundled Qt and of the transcription tools are listed in [installer/THIRD-PARTY.txt](installer/THIRD-PARTY.txt).

"Evening Walk" in the pictures is a fictional piece made for testing.
