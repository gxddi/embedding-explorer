![Embedding Explorer point cloud](docs/embedding-explorer.webp)
# Embedding Explorer

Implementation of Hugging Face's AutoModel to load open embedding models and create vector databases of popular online datasets of personal interest (e.g. Top Github repos, Devpost submissions to hackathons of interest) and visualize them in 3D w/ PCA.

Currently the implementation at [gaddielwb.com/projects/embedding-explorer](https://gaddielwb.com/projects/embedding-explorer) pulls in and runs EmbeddingGemma3 (300M) as the encoder-transformer model of choice.

## Set up (Mac/Linux)

### Building

```bash
# Clone repo
git clone https://github.com/gxddi/embedding-explorer
cd embedding-explorer

# GitHub token for fetch (keep this shell open when running the app)
export GITHUB_TOKEN='your-github-token'

# Setup dependencies
./scripts/setup.sh

mkdir build | cd build
cmake -S ../ -B ./
# build binary of choice
make
```

Requirements:
- git
- cmake
- make
- pip (for setup script)
- cjson
- curl
- openssl

### Guide
TBA

## Data
- GitHub's 1000 most starred repos, embedded from their readmes
- Projects submitted to UofTHacks, Hack the North, TreeHacks and HackMIT, embedded from their Devpost write-ups
- S&P 500 companies, embedded from the introductions of their Wikipedia articles. Those texts are licensed [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/), and each point links to its article
- Y Combinator companies, embedded from their descriptions in YC's directory, by way of [yc-oss](https://github.com/yc-oss/api)

## Motivations
Originally created to index GitHub and DevPost to find projects similar to the ones I was working on but realized that this is pretty much just [Exa](https://exa.ai/). 

## Contributions

### AI Contributions
- Heavy contributions to the devpost implementation of fetch/
- Heavy contributions to the actual server, adapted from some of my [boilerplate](https://github.com/gxddi/boilerplate/tree/main/website-stack)

---

#### Made with 🧠



