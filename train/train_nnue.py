import argparse
import os
import struct
import time
import numpy as np
import torch
import torch.nn as nn
from torch.utils.data import Dataset, DataLoader

RECORD_SIZE = 64
NUM_FEATURES = 836  # 768 piece-sq + 64 frozen-sq + 4 spell-charge flags
HIDDEN_SIZE = 256
QA = 255
QB = 64
SCALE = 400


class SpellChessBinDataset(Dataset):
    def __init__(self, bin_path: str):
        file_size = os.path.getsize(bin_path)
        assert file_size % RECORD_SIZE == 0, f"Corrupt file size {file_size}"
        self.num_records = file_size // RECORD_SIZE
        # Memory-map the 64-byte binary records for zero-copy streaming
        dtype = np.dtype([
            ("boards", "<u8", (6,)),
            ("frozen", "<u8"),
            ("score", "<i2"),
            ("result", "u1"),
            ("stm", "u1"),
            ("jump_sq", "u1"),
            ("freeze_chg", "u1"),
            ("jump_chg", "u1"),
            ("cooldowns", "u1"),
        ])
        self.data = np.memmap(bin_path, dtype=dtype, mode="r")

    def __len__(self) -> int:
        return self.num_records

    def __getitem__(self, idx: int):
        rec = self.data[idx]
        boards = rec["boards"]
        white_occ = int(boards[0])
        pawns = int(boards[1])
        knights = int(boards[2])
        diag = int(boards[3])
        ortho = int(boards[4])
        kings = int(boards[5])

        queens = diag & ortho
        bishops = diag ^ queens
        rooks = ortho ^ queens
        all_occ = pawns | knights | bishops | rooks | kings
        black_occ = all_occ ^ white_occ

        piece_masks = [
            pawns & white_occ, knights & white_occ, bishops & white_occ,
            rooks & white_occ, queens & white_occ, kings & white_occ,
            pawns & black_occ, knights & black_occ, bishops & black_occ,
            rooks & black_occ, queens & black_occ, kings & black_occ,
        ]

        w_feats = []
        b_feats = []

        for p_idx, mask in enumerate(piece_masks):
            # Flip piece color (0..5 <-> 6..11) and rank (sq ^ 56) for Black perspective
            b_p_idx = (p_idx + 6) if p_idx < 6 else (p_idx - 6)
            m = mask
            while m:
                lsb = m & -m
                sq = lsb.bit_length() - 1
                w_feats.append(p_idx * 64 + sq)
                b_feats.append(b_p_idx * 64 + (sq ^ 56))
                m ^= lsb

        frozen = int(rec["frozen"])
        while frozen:
            lsb = frozen & -frozen
            sq = lsb.bit_length() - 1
            w_feats.append(768 + sq)
            b_feats.append(768 + (sq ^ 56))
            frozen ^= lsb

        f_chg = int(rec["freeze_chg"])
        j_chg = int(rec["jump_chg"])
        wf, bf = (f_chg & 0x0F) > 0, ((f_chg >> 4) & 0x0F) > 0
        wj, bj = (j_chg & 0x0F) > 0, ((j_chg >> 4) & 0x0F) > 0

        if wf:
            w_feats.append(832); b_feats.append(834)
        if wj:
            w_feats.append(833); b_feats.append(835)
        if bf:
            w_feats.append(834); b_feats.append(832)
        if bj:
            w_feats.append(835); b_feats.append(833)

        stm = int(rec["stm"])  # 0 = White, 1 = Black
        raw_score = float(rec["score"])
        raw_wdl = float(rec["result"]) / 2.0  # 1.0 = White win, 0.5 = Draw, 0.0 = Black win

        # Convert targets to Side-To-Move perspective
        stm_score = raw_score if stm == 0 else -raw_score
        stm_wdl = raw_wdl if stm == 0 else (1.0 - raw_wdl)

        us_feats = w_feats if stm == 0 else b_feats
        them_feats = b_feats if stm == 0 else w_feats

        return us_feats, them_feats, stm_score, stm_wdl


def collate_sparse(batch):
    us_indices, us_offsets = [], [0]
    them_indices, them_offsets = [], [0]
    scores, wdls = [], []

    for us_f, them_f, sc, wdl in batch:
        us_indices.extend(us_f)
        us_offsets.append(len(us_indices))
        them_indices.extend(them_f)
        them_offsets.append(len(them_indices))
        scores.append(sc)
        wdls.append(wdl)

    return (
        torch.tensor(us_indices, dtype=torch.long),
        torch.tensor(us_offsets[:-1], dtype=torch.long),
        torch.tensor(them_indices, dtype=torch.long),
        torch.tensor(them_offsets[:-1], dtype=torch.long),
        torch.tensor(scores, dtype=torch.float32),
        torch.tensor(wdls, dtype=torch.float32),
    )


class SpellNNUE(nn.Module):
    def __init__(self):
        super().__init__()
        self.ft = nn.EmbeddingBag(NUM_FEATURES, HIDDEN_SIZE, mode="sum")
        self.ft_bias = nn.Parameter(torch.zeros(HIDDEN_SIZE))
        self.out = nn.Linear(HIDDEN_SIZE * 2, 1)

        nn.init.normal_(self.ft.weight, mean=0.0, std=0.05)
        nn.init.normal_(self.out.weight, mean=0.0, std=0.05)
        nn.init.zeros_(self.out.bias)

    def forward(self, us_idx, us_off, them_idx, them_off):
        us_acc = torch.clamp(self.ft(us_idx, us_off) + self.ft_bias, 0.0, 1.0)
        them_acc = torch.clamp(self.ft(them_idx, them_off) + self.ft_bias, 0.0, 1.0)
        # Squared Clipped ReLU (SCReLU) for stronger non-linear tactical expressiveness
        hidden = torch.cat([us_acc * us_acc, them_acc * them_acc], dim=1)
        return self.out(hidden).squeeze(-1) * SCALE

    def export_quantized(self, out_path: str):
        os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
        with torch.no_grad():
            ft_w = torch.round(self.ft.weight.cpu() * QA).clamp(-32767, 32767).to(torch.int16).numpy()
            ft_b = torch.round(self.ft_bias.cpu() * QA).clamp(-32767, 32767).to(torch.int16).numpy()
            out_w = torch.round(self.out.weight.cpu().squeeze(0) * QB).clamp(-32767, 32767).to(torch.int16).numpy()
            out_b = int(torch.round(self.out.bias.cpu() * (QA * QB)).item())

        with open(out_path, "wb") as f:
            # Header: Magic "SNN1", NUM_FEATURES, HIDDEN_SIZE, QA, QB, SCALE
            f.write(struct.pack("<4sIIIII", b"SNN1", NUM_FEATURES, HIDDEN_SIZE, QA, QB, SCALE))
            f.write(ft_w.tobytes())
            f.write(ft_b.tobytes())
            f.write(out_w.tobytes())
            f.write(struct.pack("<i", out_b))
        print(f"Exported quantized NNUE ({os.path.getsize(out_path) / 1024:.1f} KB) -> {out_path}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--data", type=str, default="data/smoke.bin")
    parser.add_argument("--out", type=str, default="weights/spell_gen1.nnue")
    parser.add_argument("--epochs", type=int, default=15)
    parser.add_argument("--batch-size", type=int, default=2048)
    parser.add_argument("--lr", type=float, default=1.5e-3)
    parser.add_argument("--wdl-lambda", type=float, default=0.5)
    args = parser.parse_args()

    device = torch.device("cuda" if torch.cuda.is_available() else "cpu")
    print(f"Training SpellNNUE on {device} | Dataset: {args.data}")

    dataset = SpellChessBinDataset(args.data)
    loader = DataLoader(
        dataset,
        batch_size=args.batch_size,
        shuffle=True,
        num_workers=2,
        collate_fn=collate_sparse,
        pin_memory=(device.type == "cuda"),
    )

    model = SpellNNUE().to(device)
    optimizer = torch.optim.AdamW(model.parameters(), lr=args.lr, weight_decay=1e-4)
    scheduler = torch.optim.lr_scheduler.CosineAnnealingLR(optimizer, T_max=args.epochs)

    for epoch in range(1, args.epochs + 1):
        t0 = time.time()
        total_loss = 0.0
        batches = 0

        for us_i, us_o, th_i, th_o, sc, wdl in loader:
            us_i, us_o = us_i.to(device), us_o.to(device)
            th_i, th_o = th_i.to(device), th_o.to(device)
            sc, wdl = sc.to(device), wdl.to(device)

            pred_cp = model(us_i, us_o, th_i, th_o)
            # Blend search score WDL and actual game outcome WDL (standard Bullet/Stockfish loss)
            pred_wdl = torch.sigmoid(pred_cp / 400.0)
            target_wdl = (1.0 - args.wdl_lambda) * torch.sigmoid(sc / 400.0) + args.wdl_lambda * wdl
            loss = torch.mean((pred_wdl - target_wdl) ** 2)

            optimizer.zero_grad()
            loss.backward()
            optimizer.step()

            # Clamp weights during QAT so quantized int16 never overflows
            with torch.no_grad():
                model.ft.weight.clamp_(-1.9, 1.9)
                model.out.weight.clamp_(-1.9, 1.9)

            total_loss += loss.item()
            batches += 1

        scheduler.step()
        print(f"Epoch {epoch:02d}/{args.epochs} | Loss: {total_loss / max(1, batches):.6f} | {time.time() - t0:.2f}s")

    model.export_quantized(args.out)


if __name__ == "__main__":
    main()