// SPDX-License-Identifier: AGPL-3.0-or-later
//! Preview pictures for files that are sent as they are: TDLib does not make them.

use std::io::BufReader;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicU64, Ordering};
use std::time::Duration;

use image::{DynamicImage, ImageDecoder, ImageReader};
use serde_json::{json, Value};

/// Longest side Telegram wants.
const SIDE: u32 = 320;
/// Larger pictures go without a preview: decoding them takes too much memory.
const PIXELS: u64 = 64_000_000;
/// By then a message has been sent or given up.
const KEEP: Duration = Duration::from_secs(14 * 86400);

fn small(path: &Path) -> Option<DynamicImage> {
    let mut decoder = ImageReader::new(BufReader::new(std::fs::File::open(path).ok()?)).with_guessed_format().ok()?.into_decoder().ok()?;
    let (w, h) = decoder.dimensions();
    if u64::from(w) * u64::from(h) > PIXELS {
        return None;
    }
    let orientation = decoder.orientation().ok()?;
    let picture = DynamicImage::from_decoder(decoder).ok()?;
    let mut picture = if w.max(h) > SIDE { picture.thumbnail(SIDE, SIDE) } else { picture };
    picture.apply_orientation(orientation);
    Some(picture)
}

/// Writes a small JPEG of the picture `source` into `dir` and returns it as `inputThumbnail`; `None` when the file is
/// not a picture that can be read.
pub fn make(source: &Path, dir: &Path) -> Option<Value> {
    static NEXT: AtomicU64 = AtomicU64::new(0);
    let picture = small(source)?;
    std::fs::create_dir_all(dir).ok()?;
    forget_old(dir);
    let name = format!("{}-{}.jpg", crate::json::now_ms(), NEXT.fetch_add(1, Ordering::Relaxed));
    let path: PathBuf = dir.join(name);
    // JPEG has no transparency; without this it would turn black.
    let (rgba, mut rgb) = (picture.to_rgba8(), image::RgbImage::new(picture.width(), picture.height()));
    for (from, to) in rgba.pixels().zip(rgb.pixels_mut()) {
        let alpha = u32::from(from[3]);
        *to = image::Rgb([0, 1, 2].map(|i| ((u32::from(from[i]) * alpha + 255 * (255 - alpha)) / 255) as u8));
    }
    rgb.save(&path).ok()?;
    Some(json!({"@type": "inputThumbnail", "thumbnail": {"@type": "inputFileLocal", "path": path},
        "width": rgb.width(), "height": rgb.height()}))
}

fn forget_old(dir: &Path) {
    let old = |e: &std::fs::DirEntry| {
        let age = e.metadata().and_then(|m| m.modified()).ok().and_then(|t| t.elapsed().ok());
        age.is_some_and(|a| a > KEEP)
    };
    for entry in std::fs::read_dir(dir).into_iter().flatten().flatten().filter(old) {
        let _ = std::fs::remove_file(entry.path());
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn small_and_flat() {
        let dir = tempfile::tempdir().unwrap();
        let path = dir.path().join("a.png");
        image::RgbaImage::new(1000, 500).save(&path).unwrap();
        let thumb = make(&path, &dir.path().join("previews")).unwrap();
        assert_eq!((&thumb["width"], &thumb["height"]), (&json!(320), &json!(160)));
        let made = image::open(thumb["thumbnail"]["path"].as_str().unwrap()).unwrap().to_rgb8();
        assert!(made.get_pixel(5, 5).0.iter().all(|c| *c > 250));
        std::fs::write(&path, "no picture").unwrap();
        assert!(make(&path, dir.path()).is_none());
    }
}
