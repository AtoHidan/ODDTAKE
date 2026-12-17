"""Encode one prepared-shot guide with the installed LTX CPU audio encoder."""
import hashlib
import io
import json
import os
import sys
import types
from pathlib import Path

import numpy as np
import torch
from scipy.io import wavfile
from scipy.signal import resample_poly
from math import gcd

from prepared_audio_session import MAX_PAIRS, write_guides

if not 4 <= len(sys.argv) <= 2 + MAX_PAIRS * 2 or len(sys.argv) % 2:
    raise SystemExit('Usage: prepared_guide_encoder.py RUNTIME_ROOT GUIDE_WAV GUIDE_NPY [GUIDE_WAV GUIDE_NPY ...]')
root = Path(sys.argv[1])
pairs = list(zip(map(Path, sys.argv[2::2]), map(Path, sys.argv[3::2])))
sys.path[:0] = [str(root / "cache/audio-py"), str(root / "cache/ltx-audio-cpu/packages/ltx-core/src")]


class SlaneyMel(torch.nn.Module):
    """CPU size and normalization match the LTX encoder's waveform preprocessor."""

    def __init__(self, *, sample_rate, n_fft, win_length, hop_length, f_min, f_max,
                 n_mels, window_fn, center, pad_mode, power, mel_scale, norm):
        super().__init__()
        if mel_scale != "slaney" or norm != "slaney" or power != 1.0:
            raise ValueError("Unexpected upstream spectrogram settings")
        self.n_fft, self.win, self.hop = n_fft, win_length, hop_length
        self.center, self.pad_mode = center, pad_mode
        self.register_buffer("window", window_fn(win_length))
        step = np.log(6.4) / 27
        to_mel = lambda hz: hz / (200. / 3) if hz < 1000 else 15 + np.log(hz / 1000) / step
        m = np.linspace(to_mel(f_min), to_mel(f_max), n_mels + 2)
        edge = np.where(m < 15, m * (200. / 3), 1000 * np.exp(step * (m - 15)))
        points = np.linspace(0, sample_rate / 2, n_fft // 2 + 1)[:, None]
        up = (points - edge[:-2]) / (edge[1:-1] - edge[:-2])
        down = (edge[2:] - points) / (edge[2:] - edge[1:-1])
        filters = np.maximum(0, np.minimum(up, down)) * (2 / (edge[2:] - edge[:-2]))
        self.register_buffer("filters", torch.tensor(filters, dtype=torch.float32))

    def forward(self, wave):
        flat = wave.reshape(-1, wave.shape[-1])
        spec = torch.stft(flat, n_fft=self.n_fft, hop_length=self.hop, win_length=self.win,
                          window=self.window, center=self.center, pad_mode=self.pad_mode,
                          return_complex=True).abs()
        mel = spec.transpose(-2, -1) @ self.filters
        return mel.transpose(-2, -1).reshape(*wave.shape[:-1], self.filters.shape[-1], -1)


def resample(tensor, a, b):
    k = gcd(a, b)
    return torch.from_numpy(resample_poly(tensor.numpy(), b // k, a // k, axis=-1).copy())


private_audio = types.ModuleType("torchaudio")
private_audio.transforms = types.SimpleNamespace(MelSpectrogram=SlaneyMel)
private_audio.functional = types.SimpleNamespace(resample=resample)
sys.modules["torchaudio"] = private_audio

from safetensors import safe_open
from ltx_core.model.audio_vae import AudioEncoderConfigurator, encode_audio
from ltx_core.types import Audio

torch.set_num_threads(3)
audio_source = root / "assets/ltx-test/audio-vae.safetensors"
audit = os.environ.get("ODDTAKE_EXPERIMENTAL_LTX_GUIDE_AUDIT") == "1"
if audit:
    audio_source = audio_source.resolve(strict=True)
with safe_open(str(audio_source), "pt", device="cpu") as f:
    config = json.loads(f.metadata()["config"])
    model = AudioEncoderConfigurator.from_metadata({"config": config}).float().eval()
    state = {}
    for key in f.keys():
        if key.startswith("audio_vae.encoder."):
            state[key.removeprefix("audio_vae.encoder.")] = f.get_tensor(key).float()
        elif key.startswith("audio_vae.per_channel_statistics."):
            state[key.removeprefix("audio_vae.")] = f.get_tensor(key).float()
    model.load_state_dict(state, strict=True)

def encode(wav):
    rate, pcm = wavfile.read(io.BytesIO(wav))
    if rate != 24000 or pcm.ndim != 1 or pcm.dtype != np.int16:
        raise ValueError("Expected the pinned mono PCM16 24 kHz prepared guide")
    # Conditioning only. The final film retains the original unmodified prepared PCM.
    resampled = resample_poly(pcm.astype(np.float32) / 32768, 2, 1)
    rate, data = 48000, np.stack((resampled, resampled), axis=1)
    if data.ndim != 2 or data.shape[1] != 2 or data.dtype != np.float32:
        raise ValueError("Expected stereo float32 PCM guide")
    with torch.inference_mode():
        z = encode_audio(Audio(waveform=torch.from_numpy(data.T.copy())[None], sampling_rate=rate), model)
    z = z.numpy()
    if not np.isfinite(z).all() or z.shape[:2] != (1, 8) or z.shape[3] != 16:
        raise ValueError(f"Bad audio encoding: {z.shape}")
    # NPY stores outer-to-inner axes as [batch, channels, time, mel]; DGL's
    # first axis is contiguous, so loading NPY exposes [mel, time, channels, batch].
    file = io.BytesIO()
    np.save(file, np.ascontiguousarray(z, dtype=np.float32))
    print("Audio latent", z.shape, float(z.min()), float(z.max()))
    return file.getvalue()


def audit_written(wav, latent):
    print("ODDTAKE_GUIDE_USED_V1 " + json.dumps({
        "audio_vae_path": str(audio_source),
        "guide_sha256": hashlib.sha256(wav).hexdigest(),
        "latent_sha256": hashlib.sha256(latent).hexdigest(),
        "strict_encoder_tensors": len(state),
    }, sort_keys=True))


for hit in write_guides(pairs, encode, written=audit_written if audit else None):
    if hit:
        print("Audio latent reused from exact WAV in this encoder process")
