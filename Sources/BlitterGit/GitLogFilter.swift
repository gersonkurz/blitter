import BlitterCore
import Foundation

/// Smart Git Log filter matching Windows `GitRepository::matchesLogFilter`:
/// supports plain tokens (AND), `"quoted phrases"`, `-negation`, `author:<text>`, `hash:<text>`,
/// `msg:<text>`, and `date[> | >= | < | <= | =](yyyy-mm-dd | dd.mm.yyyy)`.
public enum GitLogFilter {
    private static let compareOptions: String.CompareOptions = [.caseInsensitive, .diacriticInsensitive]

    public static func matches(_ commit: GitCommit, query: String) -> Bool {
        let tokens = tokenize(query)
        guard !tokens.isEmpty else {
            return true
        }
        for rawToken in tokens {
            let negated = rawToken.hasPrefix("-") && rawToken.count > 1
            let token = negated ? String(rawToken.dropFirst()) : rawToken
            let matched = matchesToken(commit, token: token)
            if negated ? matched : !matched {
                return false
            }
        }
        return true
    }

    private static func tokenize(_ query: String) -> [String] {
        var tokens: [String] = []
        var current = ""
        var inQuotes = false
        for char in query {
            if char == "\"" {
                inQuotes.toggle()
            } else if char.isWhitespace, !inQuotes {
                if !current.isEmpty {
                    tokens.append(current)
                    current = ""
                }
            } else {
                current.append(char)
            }
        }
        if !current.isEmpty {
            tokens.append(current)
        }
        return tokens
    }

    private static func matchesToken(_ commit: GitCommit, token: String) -> Bool {
        let lower = token.lowercased()
        if lower.hasPrefix("author:") {
            let value = String(token.dropFirst("author:".count))
            return value.isEmpty || commit.author.range(of: value, options: compareOptions) != nil
        }
        if lower.hasPrefix("hash:") {
            let value = String(token.dropFirst("hash:".count)).lowercased()
            return value.isEmpty || commit.hash.lowercased().hasPrefix(value)
        }
        if lower.hasPrefix("msg:") {
            let value = String(token.dropFirst("msg:".count))
            return value.isEmpty || commit.subject.range(of: value, options: compareOptions) != nil
        }
        if lower.hasPrefix("date") {
            let rest = String(token.dropFirst("date".count))
            if let result = matchesDateComparison(commit.date, expression: rest) {
                return result
            }
        }
        return commit.subject.range(of: token, options: compareOptions) != nil
            || commit.author.range(of: token, options: compareOptions) != nil
            || commit.hash.lowercased().hasPrefix(lower)
    }

    private static func matchesDateComparison(_ date: Date, expression: String) -> Bool? {
        let operators = [">=", "<=", ">", "<", "="]
        guard let comparison = operators.first(where: { expression.hasPrefix($0) }) else {
            return nil
        }
        let rawDate = String(expression.dropFirst(comparison.count))
        guard let dayStart = parseDay(rawDate) else {
            return nil
        }
        let calendar = Calendar.current
        let commitDay = calendar.startOfDay(for: date)
        let targetDay = calendar.startOfDay(for: dayStart)
        switch comparison {
        case ">=": return commitDay >= targetDay
        case "<=": return commitDay <= targetDay
        case ">": return commitDay > targetDay
        case "<": return commitDay < targetDay
        case "=": return commitDay == targetDay
        default: return nil
        }
    }

    private static func parseDay(_ text: String) -> Date? {
        let formats = ["yyyy-MM-dd", "dd.MM.yyyy"]
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        for format in formats {
            formatter.dateFormat = format
            if let parsed = formatter.date(from: text) {
                return parsed
            }
        }
        return nil
    }
}
