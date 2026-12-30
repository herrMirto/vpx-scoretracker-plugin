export interface GameRecord {
  scoreId: string | null;
  date: string;
  rom: string;
  scores: number[];
  gameDuration: number | null;
  gameState: Record<string, unknown> | null;
  table: string;
  source: string;
  sourceIndex: number;
  vpxFileName: string | null;
  vpxFileHash: string | null;
  synced: boolean;
  syncError: string | null;
}

export interface ScanWarning {
  source: string;
  message: string;
}

export interface ScanSnapshot {
  generatedAt: string;
  tablesRoot: string;
  sourcesScanned: number;
  vpxFilesFound: number;
  games: GameRecord[];
  warnings: ScanWarning[];
}

export interface MachineHighScore {
  label: string;
  shortLabel: string | null;
  initials: string;
  score: number;
}

export interface NvramDocument {
  rom: string;
  highScores: MachineHighScore[];
}

export interface UpdateState { version: string; failed: boolean }

export type OnlineState = { available: false } | { available: true; enabled: boolean; initials: string; username: string };
