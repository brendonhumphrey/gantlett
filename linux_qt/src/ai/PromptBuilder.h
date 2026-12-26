#pragma once

#include <QJsonObject>
#include <QString>

// The single source of truth for how the assistant is instructed to edit a chart (the
// Mac's AIPromptBuilder). The operations schema is used two ways: as the API backend's
// tool input_schema, and embedded in the CLI prompt as the required reply format. Both
// backends therefore produce the same batch shape, read by the same parser.
namespace PromptBuilder {
const QString &operationsSchemaJSON();
QJsonObject operationsSchemaObject();
// The in-app assistant's system prompt: assistantPreamble(), who it is and what it can see,
// then chartGuide(), how charts and operations work, which is also what gantlett-mcp's
// edit_chart describes to other clients.
const QString &systemPrompt();
const QString &assistantPreamble();
const QString &chartGuide();
// Appended to the CLI prompt only; the API path uses the schema as a tool instead.
const QString &cliResponseFormatInstructions();
// Added to the CLI's system prompt when a folder of source code is attached.
QString codebaseInstructions(const QString &path);
} // namespace PromptBuilder
