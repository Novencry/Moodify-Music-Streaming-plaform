// Baby pink; Moodify sends the colour picked in Settings with each play.
export const DEFAULT_COLOR = 0xf4c2c2;

// Discord markdown is escaped so a title like "*Live* [2024]" shows as written.
export function escapeMarkdown(text) {
  return String(text ?? '').replace(/[\\*_~`|>[\]()#-]/g, '\\$&');
}

// "Started playing **Song by Artist**", the song linked to the video it plays.
export function nowPlayingMessage(track, videoId, color = DEFAULT_COLOR) {
  const name = track.artist ? `${track.title} by ${track.artist}` : track.title;
  const label = `**${escapeMarkdown(name)}**`;
  const song = videoId ? `[${label}](https://www.youtube.com/watch?v=${videoId})` : label;
  return {
    embeds: [{ description: `Started playing ${song}`, color }],
    allowedMentions: { parse: [] },
  };
}

// Posts the now-playing line in a text channel of the server the bot plays
// in. A channel that is gone, in another server or not writable is logged
// once and skipped: the music never waits on it.
export function createAnnouncer({ client, log = console.log }) {
  const warned = new Set();
  const warnOnce = (channelId, message) => {
    if (warned.has(channelId)) return;
    warned.add(channelId);
    log(`[announce] ${message}`);
  };

  return async function announce(guildId, channelId, track, videoId, color = DEFAULT_COLOR) {
    const channel = client.guilds.cache.get(guildId)?.channels.cache.get(channelId);
    if (!channel?.isTextBased?.() || typeof channel.send !== 'function') {
      warnOnce(channelId, `Channel ${channelId} is not a text channel in this server; no now-playing message.`);
      return;
    }
    try {
      await channel.send(nowPlayingMessage(track, videoId, color));
    } catch (error) {
      warnOnce(channelId, `Could not post in #${channel.name} (give the bot View Channel, Send Messages and Embed Links there): ${error?.message ?? error}`);
    }
  };
}
