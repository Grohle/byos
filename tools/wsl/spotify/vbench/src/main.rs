// Decode an Ogg Vorbis file with symphonia (the decoder librespot 0.8 uses) to f32, as librespot
// does before its pipe/ALSA sink, and report how much audio was decoded. CPU time is measured
// outside (/proc or `time`).
use symphonia::core::{
    audio::SampleBuffer, codecs::DecoderOptions, formats::FormatOptions, io::MediaSourceStream,
    meta::MetadataOptions, probe::Hint,
};

fn main() {
    let p = std::env::args().nth(1).expect("usage: vbench file.ogg");
    let f = std::fs::File::open(&p).expect("open");
    let mss = MediaSourceStream::new(Box::new(f), Default::default());
    let mut h = Hint::new();
    h.with_extension("ogg");
    let pr = symphonia::default::get_probe()
        .format(&h, mss, &FormatOptions::default(), &MetadataOptions::default())
        .expect("probe");
    let mut fmt = pr.format;
    let tr = fmt.default_track().expect("track").clone();
    let mut dec = symphonia::default::get_codecs()
        .make(&tr.codec_params, &DecoderOptions::default())
        .expect("decoder");
    let mut n: u64 = 0;
    let mut sb: Option<SampleBuffer<f32>> = None;
    while let Ok(pk) = fmt.next_packet() {
        if let Ok(b) = dec.decode(&pk) {
            if sb.is_none() {
                sb = Some(SampleBuffer::<f32>::new(b.capacity() as u64, *b.spec()));
            }
            let s = sb.as_mut().unwrap();
            s.copy_interleaved_ref(b);
            n += s.len() as u64 / 2;
        }
    }
    println!("frames {} = {:.1} s audio", n, n as f64 / 44100.0);
}
