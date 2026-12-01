import type { Api, Model } from '@earendil-works/pi-ai'

// Removed chat entries from the MIT-licensed @earendil-works/pi-ai 0.87.1 catalog.
// Preserve their request and input metadata for existing configurations. Prefer the live catalog.
export const previousProviderModels: Record<string, Model<Api>[]> = {
  fireworks: [
    {
      id: "accounts/fireworks/models/deepseek-v4-flash-0731",
      name: "DeepSeek V4 Flash 0731",
      provider: "fireworks",
      reasoning: true,
      input: ["text"],
      cost: {"input":0.22,"output":0.66,"cacheRead":0.007,"cacheWrite":0},
      contextWindow: 1000000,
      maxTokens: 384000,
      api: "anthropic-messages",
      baseUrl: "https://api.fireworks.ai/inference",
      compat: {
        "allowEmptySignature": true,
        "sendSessionAffinityHeaders": true,
        "supportsEagerToolInputStreaming": false,
        "supportsCacheControlOnTools": false,
        "supportsLongCacheRetention": false,
        "forceAdaptiveThinking": true
      },
      thinkingLevelMap: {"off":"none","minimal":null,"low":"low","medium":null,"high":"high","xhigh":null,"max":"max"},
    },
    {
      id: "accounts/fireworks/models/deepseek-v4-flash-vision-exp",
      name: "DeepSeek V4 Flash Vision Exp",
      provider: "fireworks",
      reasoning: true,
      input: ["text","image"],
      cost: {"input":0.22,"output":0.66,"cacheRead":0.007,"cacheWrite":0},
      contextWindow: 1000000,
      maxTokens: 384000,
      api: "anthropic-messages",
      baseUrl: "https://api.fireworks.ai/inference",
      compat: {
        "allowEmptySignature": true,
        "sendSessionAffinityHeaders": true,
        "supportsEagerToolInputStreaming": false,
        "supportsCacheControlOnTools": false,
        "supportsLongCacheRetention": false,
        "forceAdaptiveThinking": true
      },
      thinkingLevelMap: {"off":"none","minimal":null,"low":"low","medium":null,"high":"high","xhigh":null,"max":"max"},
      inputLimits: {
        "images": {
          "resize": {
            "maxWidth": 2000,
            "maxHeight": 2000,
            "maxBytes": 4718592,
            "jpegQuality": 80
          }
        }
      },
    },
    {
      id: "accounts/fireworks/models/deepseek-v4-pro",
      name: "DeepSeek V4 Pro",
      provider: "fireworks",
      reasoning: true,
      input: ["text"],
      cost: {"input":1.2,"output":1.2,"cacheRead":0.6,"cacheWrite":0},
      contextWindow: 1000000,
      maxTokens: 384000,
      api: "anthropic-messages",
      baseUrl: "https://api.fireworks.ai/inference",
      compat: {
        "allowEmptySignature": true,
        "sendSessionAffinityHeaders": true,
        "supportsEagerToolInputStreaming": false,
        "supportsCacheControlOnTools": false,
        "supportsLongCacheRetention": false,
        "forceAdaptiveThinking": true
      },
      thinkingLevelMap: {"off":"none","minimal":null,"low":null,"medium":null,"high":"high","xhigh":null,"max":"max"},
    },
    {
      id: "accounts/fireworks/models/deepseek-v4-pro-0813",
      name: "DeepSeek V4 Pro 0813",
      provider: "fireworks",
      reasoning: true,
      input: ["text"],
      cost: {"input":1.32,"output":3.96,"cacheRead":0.044,"cacheWrite":0},
      contextWindow: 1000000,
      maxTokens: 384000,
      api: "anthropic-messages",
      baseUrl: "https://api.fireworks.ai/inference",
      compat: {
        "allowEmptySignature": true,
        "sendSessionAffinityHeaders": true,
        "supportsEagerToolInputStreaming": false,
        "supportsCacheControlOnTools": false,
        "supportsLongCacheRetention": false,
        "forceAdaptiveThinking": true
      },
      thinkingLevelMap: {"off":"none","minimal":null,"low":"low","medium":null,"high":"high","xhigh":null,"max":"max"},
    },
    {
      id: "accounts/fireworks/models/kimi-k2p6",
      name: "Kimi K2.6",
      provider: "fireworks",
      reasoning: true,
      input: ["text","image"],
      cost: {"input":0.95,"output":4,"cacheRead":0.16,"cacheWrite":0},
      contextWindow: 262000,
      maxTokens: 262000,
      api: "anthropic-messages",
      baseUrl: "https://api.fireworks.ai/inference",
      compat: {
        "allowEmptySignature": true,
        "sendSessionAffinityHeaders": true,
        "supportsEagerToolInputStreaming": false,
        "supportsCacheControlOnTools": false,
        "supportsLongCacheRetention": false
      },
      inputLimits: {
        "images": {
          "resize": {
            "maxWidth": 2000,
            "maxHeight": 2000,
            "maxBytes": 4718592,
            "jpegQuality": 80
          }
        }
      },
    },
    {
      id: "accounts/fireworks/models/kimi-k2p7-code",
      name: "Kimi K2.7 Code",
      provider: "fireworks",
      reasoning: true,
      input: ["text","image"],
      cost: {"input":0.95,"output":4,"cacheRead":0.19,"cacheWrite":0},
      contextWindow: 262000,
      maxTokens: 262000,
      api: "anthropic-messages",
      baseUrl: "https://api.fireworks.ai/inference",
      compat: {
        "allowEmptySignature": true,
        "sendSessionAffinityHeaders": true,
        "supportsEagerToolInputStreaming": false,
        "supportsCacheControlOnTools": false,
        "supportsLongCacheRetention": false
      },
      inputLimits: {
        "images": {
          "resize": {
            "maxWidth": 2000,
            "maxHeight": 2000,
            "maxBytes": 4718592,
            "jpegQuality": 80
          }
        }
      },
    },
    {
      id: "accounts/fireworks/models/minimax-m2p7",
      name: "MiniMax-M2.7",
      provider: "fireworks",
      reasoning: true,
      input: ["text"],
      cost: {"input":1.2,"output":1.2,"cacheRead":0.6,"cacheWrite":0},
      contextWindow: 196608,
      maxTokens: 131072,
      api: "anthropic-messages",
      baseUrl: "https://api.fireworks.ai/inference",
      compat: {
        "allowEmptySignature": true,
        "sendSessionAffinityHeaders": true,
        "supportsEagerToolInputStreaming": false,
        "supportsCacheControlOnTools": false,
        "supportsLongCacheRetention": false,
        "forceAdaptiveThinking": true
      },
      thinkingLevelMap: {"off":null,"minimal":null,"low":"low","medium":"medium","high":"high","xhigh":null,"max":null},
    },
    {
      id: "accounts/fireworks/models/muse-glimmer-30b",
      name: "Muse Glimmer 30B",
      provider: "fireworks",
      reasoning: true,
      input: ["text","image"],
      cost: {"input":0.35,"output":1.5,"cacheRead":0.04,"cacheWrite":0},
      contextWindow: 131072,
      maxTokens: 131072,
      api: "anthropic-messages",
      baseUrl: "https://api.fireworks.ai/inference",
      compat: {
        "allowEmptySignature": true,
        "sendSessionAffinityHeaders": true,
        "supportsEagerToolInputStreaming": false,
        "supportsCacheControlOnTools": false,
        "supportsLongCacheRetention": false,
        "forceAdaptiveThinking": true
      },
      thinkingLevelMap: {"off":null,"minimal":null,"low":"low","medium":"medium","high":"high","xhigh":"xhigh","max":null},
      inputLimits: {
        "images": {
          "resize": {
            "maxWidth": 2000,
            "maxHeight": 2000,
            "maxBytes": 4718592,
            "jpegQuality": 80
          }
        }
      },
    },
    {
      id: "accounts/fireworks/models/qwen3p7-plus",
      name: "Qwen 3.7 Plus",
      provider: "fireworks",
      reasoning: true,
      input: ["text","image"],
      cost: {"input":0.4,"output":1.6,"cacheRead":0.08,"cacheWrite":0},
      contextWindow: 262144,
      maxTokens: 65536,
      api: "anthropic-messages",
      baseUrl: "https://api.fireworks.ai/inference",
      compat: {
        "allowEmptySignature": true,
        "sendSessionAffinityHeaders": true,
        "supportsEagerToolInputStreaming": false,
        "supportsCacheControlOnTools": false,
        "supportsLongCacheRetention": false,
        "forceAdaptiveThinking": true
      },
      thinkingLevelMap: {"off":"none","minimal":null,"low":"low","medium":"medium","high":"high","xhigh":null,"max":null},
      inputLimits: {
        "images": {
          "resize": {
            "maxWidth": 2000,
            "maxHeight": 2000,
            "maxBytes": 4718592,
            "jpegQuality": 80
          }
        }
      },
    },
    {
      id: "accounts/fireworks/routers/deepseek-pro-latest",
      name: "DeepSeek Pro Latest",
      provider: "fireworks",
      reasoning: true,
      input: ["text"],
      cost: {"input":1.32,"output":3.96,"cacheRead":0.044,"cacheWrite":0},
      contextWindow: 1000000,
      maxTokens: 384000,
      api: "anthropic-messages",
      baseUrl: "https://api.fireworks.ai/inference",
      compat: {
        "allowEmptySignature": true,
        "sendSessionAffinityHeaders": true,
        "supportsEagerToolInputStreaming": false,
        "supportsCacheControlOnTools": false,
        "supportsLongCacheRetention": false,
        "forceAdaptiveThinking": true
      },
      thinkingLevelMap: {"off":"none","minimal":null,"low":null,"medium":null,"high":"high","xhigh":null,"max":"max"},
    },
    {
      id: "accounts/fireworks/models/glm-5p2",
      name: "GLM 5.2",
      provider: "fireworks",
      reasoning: true,
      input: ["text"],
      cost: {"input":1.4,"output":4.4,"cacheRead":0.14,"cacheWrite":0},
      contextWindow: 1048575,
      maxTokens: 131072,
      api: "openai-completions",
      baseUrl: "https://api.fireworks.ai/inference/v1",
      compat: {
        "supportsStrictMode": true,
        "supportsStore": false,
        "supportsDeveloperRole": false,
        "sendSessionAffinityHeaders": true,
        "supportsLongCacheRetention": false
      },
      thinkingLevelMap: {"off":"none","minimal":null,"low":null,"medium":null,"high":"high","xhigh":null,"max":"max"},
    },
    {
      id: "accounts/fireworks/routers/glm-5p2-fast",
      name: "GLM 5.2 Fast",
      provider: "fireworks",
      reasoning: true,
      input: ["text"],
      cost: {"input":2.1,"output":6.6,"cacheRead":0.21,"cacheWrite":0},
      contextWindow: 1048575,
      maxTokens: 131072,
      api: "openai-completions",
      baseUrl: "https://api.fireworks.ai/inference/v1",
      compat: {
        "supportsStrictMode": true,
        "supportsStore": false,
        "supportsDeveloperRole": false,
        "sendSessionAffinityHeaders": true,
        "supportsLongCacheRetention": false
      },
      thinkingLevelMap: {"off":"none","minimal":null,"low":null,"medium":null,"high":"high","xhigh":null,"max":"max"},
    },
  ],
  mistral: [
    {
      id: "magistral-small",
      name: "Magistral Small",
      api: "mistral-conversations",
      provider: "mistral",
      baseUrl: "https://api.mistral.ai",
      reasoning: true,
      input: ["text"],
      cost: {"input":0.5,"output":1.5,"cacheRead":0.05,"cacheWrite":0},
      contextWindow: 128000,
      maxTokens: 128000,
    },
  ],
  openrouter: [
    {
      id: "anthropic/claude-3-haiku",
      name: "Anthropic: Claude 3 Haiku",
      api: "anthropic-messages",
      baseUrl: "https://openrouter.ai/api",
      provider: "openrouter",
      reasoning: false,
      input: ["text","image"],
      cost: {"input":0.25,"output":1.25,"cacheRead":0.03,"cacheWrite":0.3},
      contextWindow: 200000,
      maxTokens: 4096,
      inputLimits: {
        "images": {
          "resize": {
            "maxWidth": 2000,
            "maxHeight": 2000,
            "maxBytes": 4718592,
            "jpegQuality": 80
          }
        }
      },
    },
    {
      id: "anthropic/claude-sonnet-4",
      name: "Anthropic: Claude Sonnet 4",
      api: "anthropic-messages",
      baseUrl: "https://openrouter.ai/api",
      provider: "openrouter",
      reasoning: true,
      input: ["text","image"],
      cost: {"input":3,"output":15,"cacheRead":0.3,"cacheWrite":3.75},
      contextWindow: 200000,
      maxTokens: 64000,
      inputLimits: {
        "images": {
          "resize": {
            "maxWidth": 2000,
            "maxHeight": 2000,
            "maxBytes": 4718592,
            "jpegQuality": 80
          }
        }
      },
    },
    {
      id: "inclusionai/ling-3.0-flash-fin",
      name: "inclusionAI: Ling 3.0 Flash Fin",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: true,
      input: ["text"],
      cost: {"input":0.06,"output":0.18,"cacheRead":0.012,"cacheWrite":0},
      contextWindow: 262144,
      maxTokens: 235929,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
    },
    {
      id: "inclusionai/ling-3.0-flash-fin:free",
      name: "inclusionAI: Ling 3.0 Flash Fin (free)",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: true,
      input: ["text"],
      cost: {"input":0,"output":0,"cacheRead":0,"cacheWrite":0},
      contextWindow: 262144,
      maxTokens: 32768,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
    },
    {
      id: "inclusionai/ling-3.0-flash-sante:free",
      name: "inclusionAI: Ling 3.0 Flash Sante (free)",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: true,
      input: ["text"],
      cost: {"input":0,"output":0,"cacheRead":0,"cacheWrite":0},
      contextWindow: 262144,
      maxTokens: 32768,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
    },
    {
      id: "inclusionai/ling-3.0-flash-vl:free",
      name: "inclusionAI: Ling 3.0 Flash VL (free)",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: true,
      input: ["text","image"],
      cost: {"input":0,"output":0,"cacheRead":0,"cacheWrite":0},
      contextWindow: 262144,
      maxTokens: 32768,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
      inputLimits: {
        "images": {
          "resize": {
            "maxWidth": 2000,
            "maxHeight": 2000,
            "maxBytes": 4718592,
            "jpegQuality": 80
          }
        }
      },
    },
    {
      id: "kwaipilot/kat-coder-pro-v2.5",
      name: "Kwaipilot: KAT-Coder-Pro V2.5",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: false,
      input: ["text"],
      cost: {"input":0.74,"output":2.96,"cacheRead":0.15,"cacheWrite":0},
      contextWindow: 262144,
      maxTokens: 235929,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
    },
    {
      id: "nex-agi/nex-n2.5-mini:free",
      name: "Nex AGI: Nex-N2.5-Mini (free)",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: true,
      thinkingLevelMap: {"off":"none","minimal":null,"low":null,"medium":"medium","high":"high","xhigh":null,"max":null},
      input: ["text","image"],
      cost: {"input":0,"output":0,"cacheRead":0,"cacheWrite":0},
      contextWindow: 262144,
      maxTokens: 235929,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
      inputLimits: {
        "images": {
          "resize": {
            "maxWidth": 2000,
            "maxHeight": 2000,
            "maxBytes": 4718592,
            "jpegQuality": 80
          }
        }
      },
    },
    {
      id: "nex-agi/nex-n2.5-pro:free",
      name: "Nex AGI: Nex-N2.5-Pro (free)",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: true,
      thinkingLevelMap: {"off":"none","minimal":null,"low":null,"medium":"medium","high":"high","xhigh":null,"max":null},
      input: ["text","image"],
      cost: {"input":0,"output":0,"cacheRead":0,"cacheWrite":0},
      contextWindow: 262144,
      maxTokens: 235929,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
      inputLimits: {
        "images": {
          "resize": {
            "maxWidth": 2000,
            "maxHeight": 2000,
            "maxBytes": 4718592,
            "jpegQuality": 80
          }
        }
      },
    },
    {
      id: "qwen/qwen-plus-2025-07-28",
      name: "Qwen: Qwen Plus 0728",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: false,
      input: ["text"],
      cost: {"input":0.26,"output":0.78,"cacheRead":0,"cacheWrite":0},
      contextWindow: 1000000,
      maxTokens: 32768,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
    },
    {
      id: "qwen/qwen3-235b-a22b",
      name: "Qwen: Qwen3 235B A22B",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: true,
      input: ["text"],
      cost: {"input":0.455,"output":1.82,"cacheRead":0,"cacheWrite":0},
      contextWindow: 131072,
      maxTokens: 8192,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
    },
    {
      id: "qwen/qwen3-30b-a3b-thinking-2507",
      name: "Qwen: Qwen3 30B A3B Thinking 2507",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: true,
      thinkingLevelMap: {"off":null},
      input: ["text"],
      cost: {"input":0.2,"output":2.4,"cacheRead":0,"cacheWrite":0},
      contextWindow: 81920,
      maxTokens: 32768,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
    },
    {
      id: "qwen/qwen3-8b",
      name: "Qwen: Qwen3 8B",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: true,
      input: ["text"],
      cost: {"input":0.117,"output":0.455,"cacheRead":0,"cacheWrite":0},
      contextWindow: 131072,
      maxTokens: 8192,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
    },
    {
      id: "qwen/qwen3-coder-plus",
      name: "Qwen: Qwen3 Coder Plus",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: false,
      input: ["text"],
      cost: {"input":0.65,"output":3.25,"cacheRead":0.13,"cacheWrite":0.8125},
      contextWindow: 1000000,
      maxTokens: 65536,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
    },
    {
      id: "qwen/qwen3-max",
      name: "Qwen: Qwen3 Max",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: false,
      input: ["text"],
      cost: {"input":0.78,"output":3.9,"cacheRead":0.156,"cacheWrite":0.975},
      contextWindow: 262144,
      maxTokens: 65536,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
    },
    {
      id: "qwen/qwen3-max-thinking",
      name: "Qwen: Qwen3 Max Thinking",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: true,
      input: ["text"],
      cost: {"input":0.78,"output":3.9,"cacheRead":0,"cacheWrite":0},
      contextWindow: 262144,
      maxTokens: 65536,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
    },
    {
      id: "qwen/qwen3-vl-235b-a22b-thinking",
      name: "Qwen: Qwen3 VL 235B A22B Thinking",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: true,
      thinkingLevelMap: {"off":null},
      input: ["text","image"],
      cost: {"input":0.4,"output":4,"cacheRead":0,"cacheWrite":0},
      contextWindow: 131072,
      maxTokens: 32768,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
      inputLimits: {
        "images": {
          "resize": {
            "maxWidth": 2000,
            "maxHeight": 2000,
            "maxBytes": 4718592,
            "jpegQuality": 80
          }
        }
      },
    },
    {
      id: "qwen/qwen3-vl-32b-instruct",
      name: "Qwen: Qwen3 VL 32B Instruct",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: false,
      input: ["text","image"],
      cost: {"input":0.104,"output":0.416,"cacheRead":0,"cacheWrite":0},
      contextWindow: 131072,
      maxTokens: 32768,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
      inputLimits: {
        "images": {
          "resize": {
            "maxWidth": 2000,
            "maxHeight": 2000,
            "maxBytes": 4718592,
            "jpegQuality": 80
          }
        }
      },
    },
    {
      id: "qwen/qwen3-vl-8b-thinking",
      name: "Qwen: Qwen3 VL 8B Thinking",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: true,
      thinkingLevelMap: {"off":null},
      input: ["text","image"],
      cost: {"input":0.18,"output":2.1,"cacheRead":0,"cacheWrite":0},
      contextWindow: 131072,
      maxTokens: 32768,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
      inputLimits: {
        "images": {
          "resize": {
            "maxWidth": 2000,
            "maxHeight": 2000,
            "maxBytes": 4718592,
            "jpegQuality": 80
          }
        }
      },
    },
    {
      id: "qwen/qwen3.6-max-preview",
      name: "Qwen: Qwen3.6 Max Preview",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: true,
      input: ["text"],
      cost: {"input":1.027,"output":6.162,"cacheRead":0,"cacheWrite":1.28375},
      contextWindow: 262144,
      maxTokens: 65536,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
    },
    {
      id: "qwen/qwen3.8-27b:free",
      name: "Qwen: Qwen3.8 27B (free)",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: true,
      thinkingLevelMap: {"off":"none","minimal":null,"low":"low","medium":"medium","high":null,"xhigh":"xhigh","max":null},
      input: ["text","image"],
      cost: {"input":0,"output":0,"cacheRead":0,"cacheWrite":0},
      contextWindow: 262144,
      maxTokens: 235929,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
      inputLimits: {
        "images": {
          "resize": {
            "maxWidth": 2000,
            "maxHeight": 2000,
            "maxBytes": 4718592,
            "jpegQuality": 80
          }
        }
      },
    },
    {
      id: "sao10k/l3.1-euryale-70b",
      name: "Sao10K: Llama 3.1 Euryale 70B v2.2",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: false,
      input: ["text"],
      cost: {"input":0.85,"output":0.85,"cacheRead":0,"cacheWrite":0},
      contextWindow: 131072,
      maxTokens: 16384,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
    },
    {
      id: "unbiased/pareto",
      name: "Pareto",
      api: "openai-completions",
      baseUrl: "https://openrouter.ai/api/v1",
      provider: "openrouter",
      reasoning: false,
      input: ["text","image"],
      cost: {"input":2.5,"output":7.5,"cacheRead":0.25,"cacheWrite":0},
      contextWindow: 262144,
      maxTokens: 131072,
      compat: {
        "supportsDeveloperRole": false,
        "thinkingFormat": "openrouter",
        "supportsStrictMode": true,
        "sendSessionAffinityHeaders": true
      },
      inputLimits: {
        "images": {
          "resize": {
            "maxWidth": 2000,
            "maxHeight": 2000,
            "maxBytes": 4718592,
            "jpegQuality": 80
          }
        }
      },
    },
  ],
  together: [
    {
      id: "deepseek-ai/DeepSeek-V4-Pro",
      name: "DeepSeek V4 Pro",
      api: "openai-completions",
      provider: "together",
      baseUrl: "https://api.together.ai/v1",
      reasoning: true,
      thinkingLevelMap: {"minimal":null,"low":null,"medium":null,"high":"high","xhigh":null},
      input: ["text"],
      cost: {"input":1.74,"output":3.48,"cacheRead":0.2,"cacheWrite":0},
      compat: {
        "supportsStore": false,
        "supportsDeveloperRole": false,
        "supportsReasoningEffort": true,
        "maxTokensField": "max_tokens",
        "thinkingFormat": "together",
        "supportsLongCacheRetention": false,
        "supportsStrictMode": false
      },
      contextWindow: 512000,
      maxTokens: 384000,
    },
    {
      id: "google/gemma-4-31B-it",
      name: "Gemma 4 31B Instruct",
      api: "openai-completions",
      provider: "together",
      baseUrl: "https://api.together.ai/v1",
      reasoning: true,
      thinkingLevelMap: {"minimal":null,"low":null,"medium":null},
      input: ["text","image"],
      cost: {"input":0.39,"output":0.97,"cacheRead":0,"cacheWrite":0},
      compat: {
        "supportsStore": false,
        "supportsDeveloperRole": false,
        "supportsReasoningEffort": false,
        "maxTokensField": "max_tokens",
        "thinkingFormat": "together",
        "supportsLongCacheRetention": false,
        "supportsStrictMode": false
      },
      contextWindow: 262144,
      maxTokens: 131072,
      inputLimits: {
        "images": {
          "resize": {
            "maxWidth": 2000,
            "maxHeight": 2000,
            "maxBytes": 4718592,
            "jpegQuality": 80
          }
        }
      },
    },
    {
      id: "moonshotai/Kimi-K2.6",
      name: "Kimi K2.6",
      api: "openai-completions",
      provider: "together",
      baseUrl: "https://api.together.ai/v1",
      reasoning: true,
      thinkingLevelMap: {"minimal":null,"low":null,"medium":null},
      input: ["text","image"],
      cost: {"input":1.2,"output":4.5,"cacheRead":0.2,"cacheWrite":0},
      compat: {
        "supportsStore": false,
        "supportsDeveloperRole": false,
        "supportsReasoningEffort": false,
        "maxTokensField": "max_tokens",
        "thinkingFormat": "together",
        "supportsLongCacheRetention": false,
        "supportsStrictMode": false
      },
      contextWindow: 262144,
      maxTokens: 131000,
      inputLimits: {
        "images": {
          "resize": {
            "maxWidth": 2000,
            "maxHeight": 2000,
            "maxBytes": 4718592,
            "jpegQuality": 80
          }
        }
      },
    },
    {
      id: "moonshotai/Kimi-K2.7-Code",
      name: "Kimi K2.7 Code",
      api: "openai-completions",
      provider: "together",
      baseUrl: "https://api.together.ai/v1",
      reasoning: true,
      thinkingLevelMap: {"minimal":null,"low":null,"medium":null},
      input: ["text"],
      cost: {"input":0.95,"output":4,"cacheRead":0.19,"cacheWrite":0},
      compat: {
        "supportsStore": false,
        "supportsDeveloperRole": false,
        "supportsReasoningEffort": false,
        "maxTokensField": "max_tokens",
        "thinkingFormat": "together",
        "supportsLongCacheRetention": false,
        "supportsStrictMode": false
      },
      contextWindow: 262144,
      maxTokens: 131072,
    },
    {
      id: "openai/gpt-oss-20b",
      name: "GPT OSS 20B",
      api: "openai-completions",
      provider: "together",
      baseUrl: "https://api.together.ai/v1",
      reasoning: true,
      thinkingLevelMap: {"off":null,"minimal":null,"low":"low","medium":"medium","high":"high","xhigh":null,"max":null},
      input: ["text"],
      cost: {"input":0.05,"output":0.2,"cacheRead":0,"cacheWrite":0},
      compat: {
        "supportsStore": false,
        "supportsDeveloperRole": false,
        "supportsReasoningEffort": true,
        "maxTokensField": "max_tokens",
        "thinkingFormat": "openai",
        "supportsLongCacheRetention": false,
        "supportsStrictMode": false
      },
      contextWindow: 131072,
      maxTokens: 131072,
    },
  ],
}
