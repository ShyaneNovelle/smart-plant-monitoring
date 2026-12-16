# Contributing to Smart Plant Monitoring System

Thank you for contributing to this ESP32 + FreeRTOS project! Please follow these guidelines to keep the firmware stable and the repository organized.

## Development Workflow

1. **Fork & Branch:** Create a feature branch from `main` (e.g., `docs/update-wiring`, `fix/dht11-timeout`, `test/add-hysteresis-cases`).
2. **Keep Secrets Private:** Never commit `include/secrets.h`. Always use `config.example` as the template.
3. **Follow Code Style:** Match the `.editorconfig` settings (4-space indentation for C/C++ and Python, LF line endings).

## Verification Before Opening a Pull Request

Run both static analysis and host-native unit tests before pushing:

```bash
# Run cppcheck static analysis
pio check -e esp32dev --skip-packages

# Run host-native Unity unit tests
pio test -e native
```

## Commit Message Convention

Use clear, descriptive commit messages:
- `docs:` documentation updates
- `feat:` new features or capabilities
- `fix:` bug fixes
- `test:` adding or updating unit tests
- `ci:` CI/CD or tooling configuration
