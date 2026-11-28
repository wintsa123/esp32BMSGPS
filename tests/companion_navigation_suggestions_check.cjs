const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const test = require('node:test');
const vm = require('node:vm');

const html = fs.readFileSync(path.join(__dirname, '../android-cast/app/src/main/assets/companion-riding.html'), 'utf8');
const script = [...html.matchAll(/<script(?:\s[^>]*)?>([\s\S]*?)<\/script>/g)].map(match => match[1]).join('\n');

function fixture() {
  const replies = [];
  const searches = new Map();
  const sdk = {
    plugin(name, loaded) {
      assert.equal(name, 'AMap.AutoComplete');
      this.AutoComplete = class {
        constructor(options) { assert.equal(options.datatype, 'poi'); }
        search(query, callback) { searches.set(query, callback); }
      };
      loaded();
    },
  };
  const sandbox = {
    AbortSignal,
    location: {origin: 'https://example.test'},
    async fetch(url) {
      assert.equal(url, '/_AMapService/config');
      return {ok: true, json: async () => ({key: '0'.repeat(32)})};
    },
    AMapLoader: {load: async () => sdk},
    BmsRiding: {completeSuggestions(id, payload) { replies.push({id, ...JSON.parse(payload)}); }},
  };
  sandbox.window = sandbox;
  vm.runInNewContext(script, sandbox);
  return {sandbox, replies, searches};
}

const point = {name: 'Central Station', district: 'Downtown', address: '1 Main St', location: {
  getLng: () => 116.12345672, getLat: () => 39.5,
}};

test('only sends usable places with the GCJ coordinate and the address', async () => {
  const {sandbox, replies, searches} = fixture();
  await sandbox.suggestDestinations({id: '1', query: 'Central'});
  searches.get('Central')('complete', {tips: [point,
    {name: 'No point', location: []},
    {name: 'Bad point', location: '116,'},
    {name: 'Also valid', address: [], location: '117,39.6'},
    {name: 'Out of bounds', location: '181,39.6'},
  ]});
  assert.deepEqual(replies, [{id: '1', tips: [
    {name: 'Central Station', district: 'Downtown', address: '1 Main St', point: [116.123457, 39.5]},
    {name: 'Also valid', district: '', address: '', point: [117, 39.6]},
  ]}]);
});

test('discards a late response after new input or cancellation', async () => {
  const {sandbox, replies, searches} = fixture();
  await sandbox.suggestDestinations({id: 'old', query: 'Ce'});
  await sandbox.suggestDestinations({id: 'new', query: 'Central'});
  searches.get('Ce')('complete', {tips: [point]});
  searches.get('Central')('complete', {tips: [point]});
  await sandbox.suggestDestinations({id: 'cleared', query: 'Another'});
  sandbox.cancelSuggestions();
  searches.get('Another')('complete', {tips: [point]});
  assert.deepEqual(replies.map(reply => reply.id), ['new']);
});

test('distinguishes empty results from a provider failure', async () => {
  const {sandbox, replies, searches} = fixture();
  await sandbox.suggestDestinations({id: 'empty', query: 'Missing'});
  searches.get('Missing')('no_data');
  await sandbox.suggestDestinations({id: 'offline', query: 'Offline'});
  searches.get('Offline')('error', {info: 'provider explanation'});
  assert.deepEqual(replies, [{id: 'empty', tips: []}, {id: 'offline'}]);
});
